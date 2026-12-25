using System.Security.Cryptography;
using Companion.Launcher.Languages;

/// <summary>
/// The translations the game knows, mirroring the table in src/bof_lang.c: a patch counts only if applying it to the
/// player's USA ROM gives a pinned image. Every patch is tried for a headerless ROM and for one with a 512-byte copier
/// header, since releases of one translation differ in which they were made for. The game applies it itself at
/// start-up; nothing here writes a ROM.
/// </summary>
public static class Translations
{
    /// <param name="Headered">The usual release was made for a ROM with a copier header (tried first).</param>
    /// <param name="ImageSha256">The headerless image each known release gives (they differ only in skipped bytes).</param>
    public sealed record Entry(string Code, string Name, string Credit, bool Headered, params string[] ImageSha256);

    public const string English = "en", DefinitiveScript = "en-definitive", FrenchGoddess = "fr-wotg";

    public static readonly IReadOnlyList<Entry> All = new Entry[]
    {
        // BoFBR1.1.ips (2001, for a headered ROM) and [T+Bra11_Hexagon] give the first image; the 2010 repack
        // "[I-BR T-Varios G-Hexagon V-1.1 P-100% A-2001]" also fixes the internal checksum, giving the second.
        new("pt-BR", "Português (Brasil)", "Hexagon Traduções, v1.1", false,
            "c5aca4ca1266e450201cfb84531af2a151364156ed4e6fafc3d06dd14c2ed508",
            "7fc9347bfe21d6459f6ad7d301436dac89a375d3c4862e9dccd9622eb7f6a763"),
        new("fr", "Français", "Terminus Traduction, final (2013) or pre-final (2007)", false,
            "7447c91d804fddabb80f4bae4247d012d5aabe5b679e3914fa3516c264decad1",
            "06af07c5a96b5e32ed0826f339d73dc95dd82b22ce428c498f5dca052f9aa4d1"),
        new("it", "Italiano", "Clomax, v1.0 A (everything translated)", false, "9141f9ff1e3c4dabf5124dda63467fcaab872d83a5ad830a715ce6301002c1a2"),
        new("it-b", "Italiano (nomi in inglese)", "Clomax, v1.0 B (item, spell and enemy names in English)", false, "d8a8c8ad0a8806a4d7c724493b3474688afc1a1215af6b94ca9de0748e4793a0"),
        new("es", "Español", "Vegetal Translations, v1.3", true, "2e2fa9741e5e3bf1ef83817a01967962afb3a88fa935d08f0b30e6b824d103c4"),
        // English too, with the rewritten story of the Definitive Edition fan hack. Only that patch's text is used.
        new(DefinitiveScript, "English, Definitive Edition script", "Breath of Fire Definitive Edition 4.1; script from the War of the Goddess hack", false, "850e3cb39a0e896c1bd9e0d79491d9a9e80b8fefdf9c4931cf94e0f1ff8692c3"),
        // The same hack's story in French. Only that patch's text is used.
        new(FrenchGoddess, "Français, War of the Goddess", "Bad Company, Definitive Edition 2025 Rev.2", false, "309f2be3b001caabf9a3c21d87f8d4033fda0f3a6126c1f4482bfd8e1093d823"),
    };

    public static string NameOf(string code) => code == English ? "English" : All.FirstOrDefault(entry => entry.Code == code)?.Name ?? code;

    /// <summary>Which translation <paramref name="patch"/> makes from <paramref name="rom"/> (headerless USA data), or null.</summary>
    public static Entry? Identify(byte[] rom, byte[] patch)
    {
        string? headerless = null, headered = null;
        string Digest(bool header)
        {
            var image = ApplyIps(header ? new byte[0x200].Concat(rom).ToArray() : rom, patch);
            if (header) image = image.Length < 0x200 ? Array.Empty<byte>() : image[0x200..];
            return Convert.ToHexString(SHA256.HashData(image));
        }
        try
        {
            foreach (var entry in All)
                foreach (var header in new[] { entry.Headered, !entry.Headered })
                {
                    var digest = header ? headered ??= Digest(true) : headerless ??= Digest(false);
                    if (entry.ImageSha256.Any(want => digest.Equals(want, StringComparison.OrdinalIgnoreCase))) return entry;
                }
        }
        catch (InvalidDataException) { return null; }
        return null;
    }

    /// <summary>Applies an IPS patch to a copy of <paramref name="source"/> (records, RLE records, the truncate extension).</summary>
    public static byte[] ApplyIps(byte[] source, byte[] patch)
    {
        if (patch.Length < 8 || patch[0] != 'P' || patch[1] != 'A' || patch[2] != 'T' || patch[3] != 'C' || patch[4] != 'H')
            throw new InvalidDataException("This is not an IPS patch.");
        var output = new List<byte>(source);
        void Write(int offset, ReadOnlySpan<byte> data)
        {
            while (output.Count < offset + data.Length) output.Add(0);
            for (var i = 0; i < data.Length; i++) output[offset + i] = data[i];
        }
        var at = 5;
        while (true)
        {
            if (at + 3 > patch.Length) throw new InvalidDataException("The IPS patch ends early.");
            if (patch[at] == 'E' && patch[at + 1] == 'O' && patch[at + 2] == 'F')
            {
                at += 3;
                if (at + 3 <= patch.Length)
                {
                    var size = patch[at] << 16 | patch[at + 1] << 8 | patch[at + 2];
                    if (size < output.Count) output.RemoveRange(size, output.Count - size);
                }
                return output.ToArray();
            }
            var offset = patch[at] << 16 | patch[at + 1] << 8 | patch[at + 2];
            if (at + 5 > patch.Length) throw new InvalidDataException("The IPS patch ends early.");
            var length = patch[at + 3] << 8 | patch[at + 4];
            at += 5;
            if (length > 0)
            {
                if (at + length > patch.Length) throw new InvalidDataException("The IPS patch ends early.");
                Write(offset, patch.AsSpan(at, length));
                at += length;
            }
            else
            {
                if (at + 3 > patch.Length) throw new InvalidDataException("The IPS patch ends early.");
                var run = patch[at] << 8 | patch[at + 1];
                var fill = Enumerable.Repeat(patch[at + 2], run).ToArray();
                Write(offset, fill);
                at += 3;
            }
        }
    }

    /// <summary>The translations whose patch is in <paramref name="folder"/>, by code, with the file that provides each.</summary>
    public static IReadOnlyDictionary<string, string> Installed(string folder, string? romPath)
    {
        var found = new Dictionary<string, string>(StringComparer.Ordinal);
        if (!Directory.Exists(folder) || romPath is null || RomCheck.Check(romPath).Kind != RomCheck.Kind.Usa) return found;
        byte[] rom;
        try { rom = RomCheck.ReadData(romPath); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return found; }
        foreach (var file in Directory.EnumerateFiles(folder, "*.ips").OrderBy(name => name, StringComparer.OrdinalIgnoreCase))
        {
            try
            {
                if (new FileInfo(file).Length > LanguagePatches.MaximumBytes) continue;
                if (Identify(rom, File.ReadAllBytes(file)) is { } entry) found.TryAdd(entry.Code, Path.GetFileName(file));
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        }
        return found;
    }
}
