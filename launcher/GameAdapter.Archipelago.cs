using System.Text.Json;
using Companion.Launcher.Core;

/// <summary>The Archipelago page's tools (ArchipelagoTools does the work; this adds the window's pickers). Each tool returns
/// its result, which the launcher shows on the tool's own card (green or red) and in the status line.
/// Each one reads the page's current values, so nothing has to be saved first.</summary>
public sealed partial class GameAdapter
{
    public const string ApSection = "Archipelago";
    private const string ApInstallTitle = "Install Breath of Fire into Archipelago", ApYamlTitle = "Save player YAML", ApTestTitle = "Test connection", ApNextTitle = "What to do next";

    public IReadOnlyList<LauncherTool> Tools => DefinitiveTools.Concat(AllTools).Where(HostPlatform.Offers).ToArray();
    private LauncherTool[] AllTools => new[]
    {
        new LauncherTool("ap-next", ApNextTitle,
            "Checks each step, from installing Archipelago to joining a room, and says which one comes next.", NextStepsAsync, RequiresCleanDraft: false, Section: ApSection) { After = "ap.enabled" },
        new LauncherTool("ap-install", ApInstallTitle,
            "Adds Breath of Fire to your Archipelago install, so it can generate rooms with it. Only the computer that generates needs this.", InstallAsync, RequiresCleanDraft: false, Section: ApSection) { After = "ap.enabled" },
        new LauncherTool("ap-yaml", ApYamlTitle,
            "Writes your player file for generating a room: your Slot name, DeathLink, the key items and the progression choice from this page.", SaveYamlAsync, RequiresCleanDraft: false, Section: ApSection) { After = ArchipelagoTools.ProgressionId },
        new LauncherTool("ap-test", ApTestTitle,
            "Tries the Server, Port, Slot name and Password below on the room now, without starting the game.", TestConnectionAsync, RequiresCleanDraft: false, Section: ApSection) { After = "ap.password" },
        new LauncherTool("gba-check", GbaCheckTitle,
            "Checks the GBA ROM above: verified, or why it is not the Breath of Fire (USA) GBA ROM the GBA battle UI needs.", CheckGbaRomAsync, RequiresCleanDraft: false, Section: "Battles") { After = NativeConfig.GbaRomId },
    };

    // ---------------------------------------------------------------- where Archipelago is

    private string RememberedApFile => Path.Combine(DataRoot, GameId, "archipelago-folder.txt");

    /// <summary>The Archipelago install: the one the player chose before, else the usual places. Null when none is found.</summary>
    public string? FindArchipelago()
    {
        string? remembered = null;
        try { if (File.Exists(RememberedApFile)) remembered = File.ReadAllText(RememberedApFile).Trim(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        return ArchipelagoTools.Find(ArchipelagoTools.Candidates(remembered));
    }

    private void RememberArchipelago(string folder)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(RememberedApFile)!);
            File.WriteAllText(RememberedApFile, folder);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
    }

    /// <summary>Asks for the folder when Archipelago is not in the usual places (only with a window to own the picker).</summary>
    private string? ArchipelagoFolder(LauncherToolContext context, out string? problem)
    {
        problem = null;
        var found = FindArchipelago();
#if WINDOWS
        if (found is not null || context.Owner is not IWin32Window owner) return found;
        using var dialog = new FolderBrowserDialog
        {
            Description = "Archipelago was not found in the usual places. Choose the folder it is installed in (the one holding ArchipelagoLauncher.exe), or Cancel if it is not installed.",
            UseDescriptionForTitle = true,
        };
        if (dialog.ShowDialog(owner) != DialogResult.OK) return null;
        if (!ArchipelagoTools.IsArchipelagoFolder(dialog.SelectedPath))
        {
            problem = dialog.SelectedPath + " is not an Archipelago install: it has no ArchipelagoLauncher.exe, ArchipelagoGenerate.exe or custom_worlds folder. Press this again and choose the folder holding ArchipelagoLauncher.exe.";
            return null;
        }
        RememberArchipelago(dialog.SelectedPath);
        return dialog.SelectedPath;
#else
        return found;
#endif
    }

    private string ToolGameFolder(LauncherToolContext context) => Text(context.Values, FolderId) is { Length: > 0 } folder ? folder : CurrentFolder(context.Profile);

    private static string Value(IReadOnlyDictionary<string, JsonElement> values, string id) => Text(values, id) ?? "";

    /// <summary>The launcher shows it on the tool's card: green for success, red for a failure.</summary>
    private static LauncherToolResult Result(ArchipelagoTools.Outcome outcome) =>
        outcome.Ok ? LauncherToolResult.Success(outcome.Message) : LauncherToolResult.Failure(outcome.Message);

    // ---------------------------------------------------------------- the tools

    private async Task<LauncherToolResult> InstallAsync(LauncherToolContext context)
    {
        var game = ToolGameFolder(context);
        var ap = ArchipelagoFolder(context, out var problem);
        var outcome = problem is not null ? new ArchipelagoTools.Outcome(false, problem)
            : ap is null
            ? new ArchipelagoTools.Outcome(false, "Archipelago was not found on this computer. " + ArchipelagoTools.DownloadHint + " Install it, then press this again. "
                + "Only the computer that generates the room needs it: if a friend generates, send them " + ArchipelagoTools.WorldSource(game) + ".")
            : await Task.Run(() => ArchipelagoTools.InstallWorld(game, ap), context.CancellationToken);
        return Result(outcome);
    }

    /// <summary>Where Save player YAML writes without asking: Archipelago's Players folder, unless a file there by that name is someone else's.</summary>
    public string? DefaultYamlPath(string slot)
    {
        if (FindArchipelago() is not { } ap) return null;
        var path = Path.Combine(ap, "Players", ArchipelagoTools.YamlFileName(slot));
        return ArchipelagoTools.IsOwnYaml(path) ? path : null;
    }

    public static string YamlFor(IReadOnlyDictionary<string, JsonElement> values) =>
        ArchipelagoTools.BuildYaml(Value(values, "ap.slot"), Value(values, ArchipelagoTools.KeyItemsId) != "vanilla",
            Value(values, ArchipelagoTools.ProgressionId) != "off", Value(values, "ap.deathlink") == "on");

    private Task<LauncherToolResult> SaveYamlAsync(LauncherToolContext context)
    {
        var slot = Value(context.Values, "ap.slot");
        if (ArchipelagoTools.SlotProblem(slot) is { } problem)
        {
            return Task.FromResult(Result(new(false, problem)));
        }
        var path = DefaultYamlPath(slot);
        var intoPlayers = path is not null;
        if (path is null)
        {
#if WINDOWS
            if (context.Owner is not IWin32Window owner)
            {
                return Task.FromResult(Result(new(false, "Archipelago was not found, so there is no Players folder to save into. " + ArchipelagoTools.DownloadHint)));
            }
            var players = FindArchipelago() is { } ap ? Path.Combine(ap, "Players") : null;
            using var dialog = new SaveFileDialog
            {
                Title = "Save your Archipelago player YAML",
                FileName = ArchipelagoTools.YamlFileName(slot),
                Filter = "Archipelago player files (*.yaml)|*.yaml",
                DefaultExt = "yaml",
                OverwritePrompt = true,
                InitialDirectory = players is not null && Directory.Exists(players) ? players : Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments),
            };
            if (dialog.ShowDialog(owner) != DialogResult.OK) throw new OperationCanceledException();
            path = dialog.FileName;
            intoPlayers = players is not null && SamePath(Path.GetDirectoryName(path), players);
#else
            // No Archipelago here: the file goes beside the game, ready to send to whoever generates the room.
            path = Path.Combine(ToolGameFolder(context), "archipelago", ArchipelagoTools.YamlFileName(slot));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
#endif
        }
        try { ArchipelagoTools.WriteYaml(path, YamlFor(context.Values)); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return Task.FromResult(Result(new(false, $"Could not save {path}: {error.Message}")));
        }
        return Task.FromResult(Result(new(true, intoPlayers
            ? $"Saved {path}. Next: in the Archipelago Launcher choose Generate. It makes one room from every YAML in its Players folder, so move out any you do not want in this game. Then host the result (Host in the Archipelago Launcher, or upload it on archipelago.gg) and fill in Server, Port and Slot name here."
            : $"Saved {path}. Next: send it to whoever generates the room, or put it in Archipelago's Players folder and choose Generate in the Archipelago Launcher.")));
    }

    /// <summary>The password the test sends: the row's new text, or the stored one when the row only says one is saved.</summary>
    public static string TestPassword(IReadOnlyDictionary<string, JsonElement> values, string gameFolder)
    {
        var typed = Value(values, "ap.password");
        return typed == NativeConfig.ApPasswordStored ? NativeConfig.StoredApPassword(gameFolder) : typed;
    }

    private async Task<LauncherToolResult> TestConnectionAsync(LauncherToolContext context)
    {
        string password;
        try { password = TestPassword(context.Values, ToolGameFolder(context)); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException or FormatException or InvalidDataException)
        {
            return Result(new(false, "Could not read the saved password (" + error.Message + "). Type the room's password in the Password row again."));
        }
        context.Progress?.Report(new OperationProgress("Connecting to " + Value(context.Values, "ap.host").Trim() + "..."));
        var outcome = await ArchipelagoTools.TestConnectionAsync(Value(context.Values, "ap.host"), Value(context.Values, "ap.port"), Value(context.Values, "ap.slot"),
            password, ArchipelagoTools.ConnectTimeout, context.CancellationToken);
        if (outcome.Ok && Value(context.Values, "ap.enabled") != "on")
            outcome = outcome with { Message = outcome.Message + " Archipelago is Off: turn it On on this page, then press Play." };
        return Result(outcome);
    }

    private Task<LauncherToolResult> NextStepsAsync(LauncherToolContext context) =>
        Task.FromResult(Result(new(true, NextSteps(context.Values, ToolGameFolder(context)))));

    /// <summary>Each step of an Archipelago game with where it stands, and the first one still to do.</summary>
    public string NextSteps(IReadOnlyDictionary<string, JsonElement> values, string gameFolder)
    {
        var ap = FindArchipelago();
        var source = ArchipelagoTools.WorldSource(gameFolder);
        var installed = ap is null ? null : Path.Combine(ap, "custom_worlds", ArchipelagoTools.WorldFile);
        var worldCurrent = installed is not null && File.Exists(installed) && File.Exists(source)
            && File.ReadAllBytes(installed).AsSpan().SequenceEqual(File.ReadAllBytes(source));
        var slot = Value(values, "ap.slot").Trim();
        var slotProblem = ArchipelagoTools.SlotProblem(slot);
        var yaml = ap is null || slotProblem is not null ? null : Path.Combine(ap, "Players", ArchipelagoTools.YamlFileName(slot));
        var yamlSaved = yaml is not null && File.Exists(yaml);
        var on = Value(values, "ap.enabled") == "on";

        var steps = new List<(bool Done, string Text)>
        {
            (slotProblem is null, "1. Slot name: " + (slotProblem is null ? slot + "." : slotProblem)),
            (ap is not null, "2. Archipelago: " + (ap is null ? "not found on this computer. " + ArchipelagoTools.DownloadHint : "found in " + ap + ".")),
            (worldCurrent, "3. Breath of Fire in Archipelago: " + (installed is null ? "install Archipelago first."
                : worldCurrent ? "installed and up to date."
                : File.Exists(installed) ? "an older copy is installed. Press " + ApInstallTitle + "."
                : "not installed yet. Press " + ApInstallTitle + ".")),
            (yamlSaved, "4. Player YAML: " + (yamlSaved ? "saved in Archipelago's Players folder. Generate in the Archipelago Launcher and host the room (Host, or upload it on archipelago.gg)."
                : "press " + ApYamlTitle + ", then Generate in the Archipelago Launcher and host the room.")),
            (false, "5. Room: enter the Server and Port the room page shows (now " + Value(values, "ap.host").Trim() + ":" + NativeConfig.PortText(Value(values, "ap.port")) + "), then press " + ApTestTitle + "."),
            (on, "6. Archipelago is " + (on ? "On: press Play to join the room." : "Off: turn it On on this page, then press Play.")),
        };
        var next = steps.FirstOrDefault(step => !step.Done).Text ?? steps[^1].Text;
        return "Next: " + next[3..] + "\n\n"
            + "Joining a room someone else generates? Send them your player YAML (" + ApYamlTitle + ") and this game's world, " + source + "; then only steps 1, 5 and 6 are yours.\n\n"
            + string.Join("\n", steps.Select(step => step.Text));
    }
}
