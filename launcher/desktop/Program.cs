using Avalonia;
using Companion.Launcher.Avalonia;
using Companion.Launcher.Core;

/// <summary>The Companion on Linux: the same adapter as Windows, on the kit's Avalonia window.</summary>
internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        string? game = null;
        var rest = new List<string>();
        for (var i = 0; i < args.Length; i++)
            if (args[i] == "--game" && i + 1 < args.Length) game = args[++i];
            else if (args[i] == "--rom" && i + 1 < args.Length) GameAdapter.GivenRom = args[++i];     // RecompLauncher: the ROM picked there
            else if (args[i] == "--companion") { }     // for the AppImage's AppRun, which starts the game when it has arguments
            else rest.Add(args[i]);
        args = rest.ToArray();
        AppImageHome.Leave(game ?? AppContext.BaseDirectory);
        if (DirectPlay.IsRequested(args) && DirectPlay.Run(new LauncherController(new GameAdapter(gameFolder: game)), Console.Error) is { } exitCode) { Environment.ExitCode = exitCode; return; }
        CompanionApp.AdapterFactory = () => new GameAdapter(gameFolder: game);
        AppBuilder.Configure<CompanionApp>().UsePlatformDetect().WithInterFont().StartWithClassicDesktopLifetime(args);
    }
}
