/// <summary>Where the game keeps its settings and saves. Normally that is the game folder. RecompLauncher and Quiver start the game with a
/// data folder of its own, recompdata in the game folder (recomplauncher.json, issue 14), so a game played from there has them in it.
/// Nothing here copies, moves or deletes a file.</summary>
public static class DataFolder
{
    public const string Name = "recompdata";
    public const string Automatic = "auto", Launcher = "launcher", Game = "game";

    /// <summary>The folder in use. Undecided: both places hold saves and the player has not said which to use.</summary>
    public readonly record struct Choice(string Folder, bool Undecided);

    /// <summary>The launcher's data folder for this copy of the game, or null. The Linux AppImage keeps its copy of the game inside it.</summary>
    public static string? LauncherFolder(string? game)
    {
        if (HostPlatform.Mobile || string.IsNullOrWhiteSpace(game) || !Path.IsPathFullyQualified(game)) return null;
        var inside = Path.Combine(game, Name);
        if (Directory.Exists(inside)) return inside;
        var parent = Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(Path.GetFullPath(game)));
        return parent is not null && Path.GetFileName(parent) == Name ? parent : null;
    }

    public static Choice For(string game, string? chosen)
    {
        if (LauncherFolder(game) is not { } launcher || chosen == Game) return new(game, false);
        if (chosen == Launcher) return new(launcher, false);
        bool here = HasSaves(game), there = HasSaves(launcher);
        if (here || there) return new(there ? launcher : game, here && there);
        // No saves yet: the place the game has settings in. A launcher makes its folder before the first start, still empty.
        return new(File.Exists(Path.Combine(launcher, NativeConfig.ConfigFile)) || !File.Exists(Path.Combine(game, NativeConfig.ConfigFile)) ? launcher : game, false);
    }

    /// <summary>A save state, or a save with a used slot. The game writes a blank save.srm the first time it runs, which is nothing to keep.
    /// A folder that cannot be read counts as holding saves, so the player is asked instead of being shown the other one.</summary>
    public static bool HasSaves(string folder)
    {
        try
        {
            var saves = Path.Combine(folder, "saves");
            return Directory.Exists(saves) && Directory.EnumerateFiles(saves, "*", SearchOption.AllDirectories)
                .Any(file => file.EndsWith(".sav", StringComparison.OrdinalIgnoreCase) || UsedSave(file));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return true; }
    }

    /// <summary>8 KB, with the "CAPCOM!!" this game puts behind the checksum of a used slot.</summary>
    public static bool UsedSave(string file) => new FileInfo(file).Length == 8192 && File.ReadAllBytes(file).AsSpan().IndexOf("CAPCOM!!"u8) >= 0;
}
