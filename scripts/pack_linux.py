"""pack_linux.py STAGE ZIP PACKAGING_DIR ICON APPIMAGE GENSQUASHFS RUNTIME

Turns the staged Linux folder into a zip and an AppImage. The system this runs on may have no executable bit, so which
files are programs is read from the files themselves (ELF or #!) and written into both archives.
"""
import hashlib
import io
import os
import subprocess
import sys
import tempfile
import zipfile

from PIL import Image

RUNTIME_SHA256 = "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"  # type2-runtime release 20251108


def is_program(path):
    with open(path, "rb") as f:
        head = f.read(4)
    return head == b"\x7fELF" or head[:2] == b"#!"


def tree(root):
    for folder, dirs, files in os.walk(root):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(folder, name)
            yield os.path.relpath(path, root).replace(os.sep, "/"), path


def make_zip(stage, out):
    top = os.path.basename(stage)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, path in tree(stage):
            info = zipfile.ZipInfo.from_file(path, f"{top}/{name}")
            info.create_system = 3  # Unix: the permissions below count
            info.external_attr = (0o100755 if is_program(path) else 0o100644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(path, "rb") as f:
                z.writestr(info, f.read(), compresslevel=9)


def make_appimage(stage, packaging, icon, out, gensquashfs, runtime):
    data = open(runtime, "rb").read()
    if hashlib.sha256(data).hexdigest() != RUNTIME_SHA256:
        sys.exit("the AppImage runtime is not the pinned release")
    with tempfile.TemporaryDirectory() as tmp:
        png = os.path.join(tmp, "icon.png")
        Image.open(icon).resize((256, 256), Image.LANCZOS).save(png)
        entries = [("AppRun", os.path.join(packaging, "AppRun"), 0o755),
                   ("breath-of-fire.desktop", os.path.join(packaging, "breath-of-fire.desktop"), 0o644),
                   ("breath-of-fire.png", png, 0o644), (".DirIcon", png, 0o644),
                   ("recomplauncher.json", os.path.join(stage, "recomplauncher.json"), 0o644)]
        entries += [(f"game/{n}", p, 0o755 if is_program(p) else 0o644) for n, p in tree(stage)]
        folders = sorted({"/".join(n.split("/")[:i]) for n, _, _ in entries for i in range(1, n.count("/") + 1)})
        listing = os.path.join(tmp, "files.txt")
        with open(listing, "w", encoding="utf-8", newline="\n") as f:
            for d in folders:
                f.write(f'dir "/{d}" 0755 0 0\n')
            for n, p, mode in entries:
                f.write(f'file "/{n}" {mode:04o} 0 0 {os.path.abspath(p).replace(os.sep, "/")}\n')
        image = os.path.join(tmp, "image.squashfs")
        # Two jobs and a small queue: this runs beside other work.
        subprocess.run([gensquashfs, "-q", "-j", "2", "-c", "zstd", "-X", "level=19", "-F", listing, image], check=True)
        with open(out, "wb") as f:
            f.write(data)
            f.write(open(image, "rb").read())


if __name__ == "__main__":
    stage, zip_out, packaging, icon, image_out, gen, runtime = sys.argv[1:8]
    for old in (zip_out, image_out):
        if os.path.exists(old):
            os.remove(old)
    make_zip(stage, zip_out)
    if gen and runtime:
        make_appimage(stage, packaging, icon, image_out, gen, runtime)
    else:
        print("no GENSQUASHFS and APPIMAGE_RUNTIME: zip only")
