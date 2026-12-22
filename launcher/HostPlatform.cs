using System.Diagnostics;
using Companion.Launcher.Core;

/// <summary>
/// What differs between the systems this one adapter serves: Windows (WinForms shell), Linux (desktop\) and Android
/// (android\, both on the kit's Avalonia shell). Options a system has no use for are not shown there; their values stay
/// in the game's files untouched, so a folder moved between systems keeps every setting.
/// </summary>
public static class HostPlatform
{
    public static bool Mobile { get; } = OperatingSystem.IsAndroid();
    /// <summary>The launch route the Android host accepts instead of a program path.</summary>
    public const string PackageRoute = "game";
    /// <summary>Set by the Android host: whether the game's own process is alive.</summary>
    public static Func<bool>? PackageGameRunning { get; set; }

    private static readonly HashSet<string> WindowsVoice = new() { "access.tts", "access.tts_rate", "access.tts_voice" };
    /// <summary>A phone has one full-screen window and no keyboard, and draws without the desktop shader stage.
    /// Tapping the game's menus is switched on the game's own touch panel.</summary>
    private static readonly HashSet<string> DesktopOnly = new()
    {
        GameAdapter.FolderId, "video.fullscreen", "video.scale", "video.vsync", "video.shader", "video.pacing",
        "input.mouse", "input.mouse_pointer", "game.fieldguide_window", ArchipelagoTools.KeyItemsId, ArchipelagoTools.ProgressionId,
    };
    private static readonly HashSet<string> KeyboardSections = new() { "Hotkeys", "Keyboard", "Save states" };
    /// <summary>Tools that work on an Archipelago install, which only a computer has.</summary>
    private static readonly HashSet<string> DesktopTools = new() { "ap-next", "ap-install", "ap-yaml" };

    public static bool Offers(OptionDefinition option) => Offers(option, OperatingSystem.IsWindows(), Mobile);
    public static bool Offers(OptionDefinition option, bool windows, bool mobile) =>
        (windows || !WindowsVoice.Contains(option.Id)) && !(mobile && (DesktopOnly.Contains(option.Id) || KeyboardSections.Contains(option.Section)));
    public static bool Offers(LauncherTool tool) => !(Mobile && DesktopTools.Contains(tool.Id));

    /// <summary>Linux: whether any process runs the program at this path (one of another user's cannot be read and is not ours).</summary>
    public static bool RunsOnLinux(string program)
    {
        foreach (var process in Process.GetProcesses())
            using (process)
            {
                try { if (new FileInfo($"/proc/{process.Id}/exe").LinkTarget == program) return true; }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
            }
        return false;
    }
}
