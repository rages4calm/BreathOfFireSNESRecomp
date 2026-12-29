using Companion.Launcher.Windows;

internal static class Program
{
    /// <summary>--game FOLDER opens on another copy of the game; otherwise the folder this launcher sits in (or the saved one).</summary>
    [STAThread]
    private static int Main(string[] args)
    {
        string? game = null;
        var rest = new List<string>();
        for (var i = 0; i < args.Length; i++)
            if (args[i] == "--game" && i + 1 < args.Length) game = args[++i];
            else if (args[i] == "--rom" && i + 1 < args.Length) GameAdapter.GivenRom = args[++i];     // RecompLauncher: the ROM picked there
            else if (args[i] == "--companion") { }     // for the AppImage's AppRun, which starts the game when it has arguments
            else rest.Add(args[i]);
        return CompanionApplication.Run(new GameAdapter(gameFolder: game), rest.ToArray());
    }
}
