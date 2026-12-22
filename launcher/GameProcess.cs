using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

/// <summary>
/// Whether this copy of the game is running. The game rewrites config.ini, language.txt and music.txt itself, so the launcher
/// does not write them while it plays. Each candidate's image path is read with the least access Windows offers;
/// a process that cannot be opened at all counts as running, to stay safe.
/// </summary>
public static class GameProcess
{
    public static readonly string ExeName = OperatingSystem.IsWindows() ? "BreathOfFireSNESRecomp.exe" : "BreathOfFireSNESRecomp";
    /// <summary>The file that marks a game folder. On Android the game is inside the app and the folder holds only its files.</summary>
    public static readonly string Marker = HostPlatform.Mobile ? "config.default.ini" : ExeName;

    [DllImport("kernel32.dll", SetLastError = true)] private static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] private static extern bool QueryFullProcessImageNameW(IntPtr process, int flags, StringBuilder name, ref int size);
    [DllImport("kernel32.dll")] private static extern bool GetExitCodeProcess(IntPtr process, out uint code);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);

    public static bool IsRunning(string gameFolder)
    {
        if (string.IsNullOrEmpty(gameFolder)) return false;
        if (HostPlatform.Mobile) return HostPlatform.PackageGameRunning?.Invoke() == true;
        if (OperatingSystem.IsLinux()) return HostPlatform.RunsOnLinux(Path.GetFullPath(Path.Combine(gameFolder, ExeName)));
        if (!OperatingSystem.IsWindows()) return false;
        var expected = Path.GetFullPath(Path.Combine(gameFolder, ExeName));
        foreach (var process in Process.GetProcessesByName(Path.GetFileNameWithoutExtension(ExeName)))
            using (process)
            {
                var handle = OpenProcess(0x1000, false, process.Id);   // PROCESS_QUERY_LIMITED_INFORMATION
                if (handle == IntPtr.Zero)
                {
                    if (Marshal.GetLastWin32Error() == 87) continue;    // already gone
                    return true;
                }
                try
                {
                    var name = new StringBuilder(32768);
                    var size = name.Capacity;
                    if (QueryFullProcessImageNameW(handle, 0, name, ref size))
                    {
                        if (string.Equals(Path.GetFullPath(name.ToString()), expected, StringComparison.OrdinalIgnoreCase)) return true;
                    }
                    else if (!(GetExitCodeProcess(handle, out var code) && code != 259)) return true;   // still active and unreadable
                }
                finally { CloseHandle(handle); }
            }
        return false;
    }
}
