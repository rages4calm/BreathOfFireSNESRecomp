/// <summary>
/// The Companion when an AppImage started it (packaging/linux/AppRun). The AppImage's own variables would reach the game as
/// well, and the engine keeps config.ini and saves beside the file named in APPIMAGE. The game that the Companion starts is
/// not in the AppImage but in the player's data folder: with APPIMAGE set it read no setting made here (up to 0.3.23).
/// </summary>
public static class AppImageHome
{
    private static readonly string[] Variables = { "APPIMAGE", "APPDIR", "ARGV0", "OWD" };

    /// <summary>Takes the variables away, for this program and all it starts, and brings along the saves that versions up to 0.3.23 left beside
    /// the AppImage. Those stay where they are. Returns how many files came along.</summary>
    public static int Leave(string gameFolder)
    {
        var image = Environment.GetEnvironmentVariable("APPIMAGE");
        if (string.IsNullOrEmpty(image)) return 0;
        foreach (var name in Variables) Environment.SetEnvironmentVariable(name, null);
        try { return BringSaves(Path.GetDirectoryName(Path.GetFullPath(image)), gameFolder); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            Console.Error.WriteLine("The saves beside the AppImage could not be copied: " + error.Message);
            return 0;
        }
    }

    private static int BringSaves(string? beside, string gameFolder)
    {
        if (beside is null || Path.GetFullPath(beside) == Path.GetFullPath(gameFolder)) return 0;
        string from = Path.Combine(beside, "saves"), to = Path.Combine(gameFolder, "saves");
        // The game was played from here already: its saves are the player's own and newer.
        if (!Directory.Exists(from) || File.Exists(Path.Combine(to, "save.srm"))) return 0;
        // Other games keep a saves folder in the same way. This game marks its own, 8 KB with "CAPCOM!!" behind the checksum of a used slot.
        if (!Directory.EnumerateFiles(from).Any(file => new FileInfo(file).Length == 8192 && File.ReadAllBytes(file).AsSpan().IndexOf("CAPCOM!!"u8) >= 0)) return 0;
        var copied = 0;
        foreach (var file in Directory.EnumerateFiles(from, "*", SearchOption.AllDirectories))
        {
            var target = Path.Combine(to, Path.GetRelativePath(from, file));
            if (File.Exists(target)) continue;
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
            copied++;
        }
        return copied;
    }
}
