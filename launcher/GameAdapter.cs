using System.Diagnostics;
using System.Globalization;
using System.Text;
using System.Text.Json;
using Companion.Launcher.Core;
using Companion.Launcher.Input;
using Companion.Launcher.Languages;
using Companion.Launcher.Music;
using Companion.Launcher.RetroAchievements;
using Companion.Launcher.Updates;

/// <summary>
/// Breath of Fire on the Companion launcher. The launcher's own choices (game folder, ROM) are kept in its
/// settings.json; everything else is the game's own files in the game folder, read fresh each time: config.ini,
/// language.txt and music.txt (NativeConfig), the music folder (Music page), languages\*.ips (Language page),
/// retroachievements.token and saves\.
/// </summary>
public sealed partial class GameAdapter : JsonGameAdapterBase, IRetroAchievementsGame, IControllerAwareGame, IGameSaves, IMusicPackGame, IJukeboxGame, ILanguageGame, IUpdatableGame, IGameTools, IGameVersion, IOptionAvailability
{
    public const string GameId = "breath-of-fire";
    public const string FolderId = "game.folder", RomId = "rom.path", DataId = "game.data";
    public const string TokenFile = "retroachievements.token", MusicFolder = "music", LanguagesFolder = "languages";
    public static readonly ProfileDescriptor Original = new("original", "USA", "original");
    private static readonly string[] LauncherKeys = { FolderId, RomId, DataId, ArchipelagoTools.KeyItemsId, ArchipelagoTools.ProgressionId };

    /// <summary>The repository's VERSION, which every host project is built with.</summary>
    public string DisplayVersion { get; } = typeof(GameAdapter).Assembly.GetName().Version is { } v ? $"{v.Major}.{v.Minor}.{v.Build}" : "";

    /// <summary>The game folder the launcher opened on.</summary>
    public string StartupFolder { get; }

    /// <param name="dataRoot">Where the launcher keeps its own files. Default: COMPANION_DATA_ROOT, else the shared Companion folder.</param>
    /// <param name="gameFolder">The game folder to use instead of the saved one (the --game argument).</param>
    public GameAdapter(string? dataRoot = null, string? gameFolder = null) : this(Prepare(dataRoot, gameFolder)) { }

    private GameAdapter((string Root, string Folder, string Data) startup) : base(BuildDefinition(startup.Folder, startup.Data, startup.Root), new[] { Original }, startup.Root)
    {
        StartupFolder = startup.Folder;
    }

    private static (string, string, string) Prepare(string? dataRoot, string? gameFolder)
    {
        var root = Path.GetFullPath(dataRoot ?? Environment.GetEnvironmentVariable("COMPANION_DATA_ROOT") ?? CompanionDataPaths.DesktopRoot());
        string? saved = null, data = null;
        try
        {
            var stored = new JsonSettingsStore(Path.Combine(Identity.ProfileDirectory(root, GameId, Original), "settings.json")).Read().Values;
            saved = Text(stored, FolderId);
            data = Text(stored, DataId);
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or JsonException) { }
        var folder = FindGameFolder(gameFolder, saved);
        return (root, folder, DataFolder.For(folder, data).Folder);
    }

    /// <summary>The --game folder if given; else the folder this launcher sits in, or one a few levels above it, that
    /// holds the game; else the saved one. The launcher's own copy comes first so that after an update (a new version
    /// folder beside the old one) it runs the new game, not the copy it was pointed at before.</summary>
    public static string FindGameFolder(string? requested, string? saved, string? launcherFolder = null)
    {
        if (!string.IsNullOrWhiteSpace(requested)) return Path.GetFullPath(requested);
        for (var directory = new DirectoryInfo(launcherFolder ?? AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
            if (HoldsGame(directory.FullName)) return directory.FullName;
        if (HoldsGame(saved)) return Path.GetFullPath(saved!);
        return saved is { Length: > 0 } && Path.IsPathFullyQualified(saved) ? saved : "";
    }

    // ---- Updates: GitHub releases of this repository, one zip per platform, or the .apk (scripts/package_release.sh, package_android.sh). ----
    public UpdateSource UpdateSource { get; } = new("rages4calm", "BreathOfFireSNESRecomp",
        new Dictionary<string, string> { ["windows-x64"] = "breathoffire-{version}-windows-x64.zip", ["linux-x64"] = "breathoffire-{version}-linux-x64.zip",
            ["android-arm64"] = "breathoffire-{version}-android-arm64.apk" },
        OperatingSystem.IsWindows() ? "Breath of Fire Companion.exe" : "Breath of Fire Companion");
    public string UpdateDataDirectory => Path.Combine(DataRoot, GameId);

    // No MigrateInstall hook: since launcher 0.13.0 every file the old package did not ship (config.ini, keybinds.ini,
    // rom.cfg, the sign-in token, the option .txt files, saves\, music\, languages\, packs\, diagnostics\ ...) is
    // carried automatically, and the release ships none of the files players edit (config.default.ini, not config.ini).

    public static bool HoldsGame(string? folder) =>
        folder is { Length: > 0 } && Path.IsPathFullyQualified(folder) && File.Exists(Path.Combine(folder, GameProcess.Marker));

    private static bool Usable(string? folder) => folder is { Length: > 0 } && Path.IsPathFullyQualified(folder) && Directory.Exists(folder);

    private static GameDefinition BuildDefinition(string folder, string data, string root)
    {
        var options = new List<OptionDefinition>
        {
            OptionDefinition.FolderPath(FolderId, "Game", "Game folder", folder,
                "The folder holding " + GameProcess.ExeName + " (the one with this Companion in it). Already set: you normally never change this. Its config.ini, music, languages and saves are the ones changed here."),
            OptionDefinition.FilePath(RomId, "Game", "Your ROM", DefaultRom(folder, data), PathPicker.File("SNES ROMs", "sfc", "smc"),
                "The full path to your own Breath of Fire (USA) ROM. It is checked, never copied or changed. Translations are added on the Language page, not by patching this file."),
        };
        if (DataFolder.LauncherFolder(folder) is not null)
            options.Add(new(DataId, "Game", "Settings and saves", OptionKind.Choice, OptionValue.From(DataFolder.Automatic),
                "RecompLauncher and Quiver keep this game's settings and saves in a folder named recompdata. Automatic uses the place your saves are in. Pick RecompLauncher / Quiver to share them with those launchers, or This game's folder for the ones the game keeps when you start it by itself. Nothing is copied, moved or deleted. Music and packs folders are in the same place.",
                Choices: new[] { new ChoiceItem(DataFolder.Automatic, "Automatic"), new ChoiceItem(DataFolder.Launcher, "RecompLauncher / Quiver"), new ChoiceItem(DataFolder.Game, "This game's folder") }));
        // The Definitive Edition page comes right after the Game page: it is what most people look for.
        options.Add(NativeConfig.DeScript);
        options.AddRange(NativeConfig.Options.Where(option => option.Section == DefinitiveSection));
        options.AddRange(NativeConfig.Options.Where(option => option.Section != DefinitiveSection));
        options.Add(NativeConfig.PalettePack(data));
        options.Add(NativeConfig.TextPack(data));
        options.Add(ArchipelagoTools.KeyItemsOption);      /* launcher-only, for the player YAML; last on the Archipelago page */
        options.Add(ArchipelagoTools.ProgressionOption);
        // Colours from the title logo: ember-black ground, fire orange, the lettering's purple. The logo itself is cut from
        // the player's own ROM the first time it is usable (see KeyArt); nothing of the game's art ships with the launcher.
        var theme = new LauncherTheme("#130D10", "#21161B", "#F08C2C", "#F6EEE6", "#B8A6A0")
        {
            // Both run the game as a program, which an Android app cannot do.
            Logo = HostPlatform.Mobile ? null : KeyArt.EnsureLogo(root, folder, DefaultRom(folder, data)),
            // The game's own cursor/confirm/cancel sounds, rendered from the player's ROM (see UiSoundsArt).
            Sounds = HostPlatform.Mobile ? null : UiSoundsArt.Ensure(root, folder, DefaultRom(folder, data)),
            Kicker = "Super Nintendo · Recompiled",
            RuleColor = "#A060E0",
        };
        return new(GameId, "Breath of Fire", "SNES recomp port · USA", options.Where(HostPlatform.Offers).ToList(), Branding: theme)
        {
            SectionIntros = new Dictionary<string, string>
            {
                [DefinitiveSection] = DefinitiveIntro,
                ["Language"] = "The game plays one script at a time: the original English, the Definitive Edition's rewritten story, or a translation. All but the original need their own .ips file, added below, and turn RetroAchievements off.",
                [ApSection] = "Play Breath of Fire in an Archipelago multiworld room with other players and games.\n"
                    + "Joining a room: fill in Server, Port, Slot name and Password, press Test connection, turn Archipelago On, then Play.\n"
                    + "Generating a room: press Install Breath of Fire into Archipelago and Save player YAML, then Generate in the Archipelago Launcher.\n"
                    + "Not sure? Press What to do next.",
            },
        };
    }

    /// <summary>The --rom argument: RecompLauncher opens the Companion with the ROM the player picked there. Only a suggestion: it is not saved.</summary>
    public static string? GivenRom { get; set; }

    /// <summary>The ROM to suggest: the path in rom.cfg (the data folder's first, then the other place's) if it is the USA ROM, else the usual file name in the game folder.</summary>
    public static string DefaultRom(string folder, string? data = null)
    {
        if (!Usable(folder)) return "";
        var candidates = new List<string>();
        foreach (var place in new[] { data, folder, DataFolder.LauncherFolder(folder) }.OfType<string>().Distinct())
        {
            try
            {
                var cached = Path.Combine(place, "rom.cfg");
                if (File.Exists(cached) && new FileInfo(cached).Length < 8192 &&
                    File.ReadAllLines(cached).Select(line => line.Trim().Trim('"')).FirstOrDefault(line => line.Length > 0) is { } line && Path.IsPathFullyQualified(line))
                    candidates.Add(line);
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException) { }
        }
        if (GivenRom is { Length: > 0 } given && Path.IsPathFullyQualified(given)) candidates.Add(given);
        candidates.Add(Path.Combine(folder, RomCheck.FileName));
        return candidates.FirstOrDefault(path => RomCheck.Check(path).Kind == RomCheck.Kind.Usa)
            ?? candidates.FirstOrDefault(File.Exists) ?? (HostPlatform.Mobile ? "" : candidates[^1]);
    }

    // ---------------------------------------------------------------- settings

    private string? readProblem;

    public override SettingsSnapshot ReadSettings(ProfileDescriptor profile)
    {
        var stored = base.ReadSettings(profile);
        var values = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        var folder = Text(stored.Values, FolderId) ?? StartupFolder;
        values[FolderId] = OptionValue.From(folder);
        if (Text(stored.Values, DataId) is DataFolder.Automatic or DataFolder.Launcher or DataFolder.Game) values[DataId] = stored.Values[DataId].Clone();
        var data = DataIn(values);
        // A saved ROM path that no longer exists gives way to this copy's own ROM, instead of blocking Play.
        var savedRom = Text(stored.Values, RomId);
        var ownRom = DefaultRom(folder, data);
        values[RomId] = OptionValue.From(savedRom is null || (!File.Exists(savedRom) && File.Exists(ownRom)) ? ownRom : savedRom);
        if (Text(stored.Values, ArchipelagoTools.KeyItemsId) is "shuffled" or "vanilla") values[ArchipelagoTools.KeyItemsId] = stored.Values[ArchipelagoTools.KeyItemsId].Clone();
        if (Text(stored.Values, ArchipelagoTools.ProgressionId) is "on" or "off") values[ArchipelagoTools.ProgressionId] = stored.Values[ArchipelagoTools.ProgressionId].Clone();
        var nativeRevision = "none";
        readProblem = null;
        if (Usable(folder))
        {
            try
            {
                var (native, revision) = NativeConfig.Read(data);
                foreach (var pair in native) values[pair.Key] = pair.Value;
                nativeRevision = revision;
            }
            catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or DecoderFallbackException)
            {
                readProblem = "Cannot read the game's settings: " + error.Message;
                nativeRevision = "unreadable";
            }
        }
        values[NativeConfig.DeScriptId] = OptionValue.From(Text(values, NativeConfig.LanguageId) == Translations.DefinitiveScript ? "on" : "off");
        foreach (var option in Definition.Options) values.TryAdd(option.Id, option.DefaultValue.Clone());
        FollowTheGame(profile, data);
        return new(values, stored.Revision + "|" + folder + "|" + data + "|" + nativeRevision);
    }

    public override IReadOnlyList<string> ValidateCustom(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values)
    {
        var errors = new List<string>();
        if (!HostPlatform.Mobile && (!values.TryGetValue(FolderId, out var folder) || !Path.IsPathFullyQualified(folder.GetString() ?? "")))
            errors.Add("Game folder: enter the full path of the folder holding " + GameProcess.ExeName + ".");
        if (!values.TryGetValue(RomId, out var rom) || !(HostPlatform.Mobile && rom.GetString() is "" or null) && !Path.IsPathFullyQualified(rom.GetString() ?? ""))
            errors.Add("Your ROM: enter the full path of your Breath of Fire (USA) ROM.");
        return errors;
    }

    public override void ApplySettings(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values, string expectedRevision)
    {
        var errors = OptionValidation.Validate(Definition, values).Concat(ValidateCustom(profile, values)).ToArray();
        if (errors.Length > 0) throw new SettingsValidationException(errors);
        Directory.CreateDirectory(ProfileDirectory(profile));
        using var gate = new FileStream(Path.Combine(ProfileDirectory(profile), "game-files.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        var current = ReadSettings(profile);
        if (current.Revision != expectedRevision) throw new SettingsConflictException();
        values = WithStory(current.Values, values);
        if (GbaProblem(current.Values, values) is { } gbaProblem) throw new SettingsValidationException(new[] { gbaProblem });

        // The launcher's own file: its two keys, plus anything else a newer launcher saved there.
        var stored = base.ReadSettings(profile);
        var json = stored.Values.Where(pair => !Definition.Options.Any(option => option.Id == pair.Key) || LauncherKeys.Contains(pair.Key))
            .ToDictionary(pair => pair.Key, pair => pair.Value.Clone(), StringComparer.Ordinal);
        foreach (var key in LauncherKeys)
            // A value never chosen stays unsaved, so it keeps following the game folder.
            if (values.TryGetValue(key, out var chosen) && (stored.Values.ContainsKey(key) || !Same(chosen, current.Values[key]))) json[key] = chosen.Clone();
        var jsonChanged = json.Count != stored.Values.Count || json.Any(pair => !stored.Values.TryGetValue(pair.Key, out var old) || !Same(old, pair.Value));
        void WriteJson() { if (jsonChanged) Store(profile).Write(json, stored.Revision); }

        var folder = Text(values, FolderId) ?? Text(current.Values, FolderId)!;
        // A different game folder, or the other settings and saves: save the choice only. Its own settings are read from it next, not overwritten with these.
        if (!SamePath(folder, current.Values[FolderId].GetString()) || !SamePath(DataIn(values), DataIn(current.Values)))
        {
            WriteJson();
            return;
        }
        // Rows this system does not show keep what the files say.
        var all = values.ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.Ordinal);
        foreach (var pair in current.Values) all.TryAdd(pair.Key, pair.Value);
        var edits = NativeConfig.Plan(DataIn(current.Values), current.Values, all, folder);
        if (edits.Count > 0)
        {
            if (!HoldsGame(folder)) throw new InvalidOperationException($"There is no {GameProcess.ExeName} in {folder}. Set the Game folder first.");
            if (readProblem is not null) throw new InvalidOperationException(readProblem);
            if (GameProcess.IsRunning(folder))
                throw new InvalidOperationException("Close the game before changing its settings here. The game saves its own settings when it closes, which would undo these.");
        }
        Commit(edits, WriteJson);
    }

    /// <summary>Writes every file, then <paramref name="last"/>. If any step fails, the files already written are put back.</summary>
    internal static void Commit(IReadOnlyList<FileEdit> edits, Action last)
    {
        var done = new List<(FileEdit Edit, string Revision)>();
        try
        {
            foreach (var edit in edits)
            {
                new NativeFileStore(edit.Path).Write(edit.Updated, edit.Revision);
                // It can hold the room password, which only Windows encrypts (Dpapi.cs).
                if (!OperatingSystem.IsWindows() && Path.GetFileName(edit.Path) == NativeConfig.ArchipelagoFile)
                    File.SetUnixFileMode(edit.Path, UnixFileMode.UserRead | UnixFileMode.UserWrite);
                done.Add((edit, NativeFileStore.Revision(edit.Updated)));
            }
            last();
        }
        catch
        {
            foreach (var (edit, revision) in Enumerable.Reverse(done))
                try
                {
                    if (edit.Original is not null) new NativeFileStore(edit.Path).Write(edit.Original, revision);
                    else if (File.Exists(edit.Path) && NativeFileStore.Revision(File.ReadAllBytes(edit.Path)) == revision) File.Delete(edit.Path);
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
            throw;
        }
    }

    public override Readiness CheckReady(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values)
    {
        var folder = FolderIn(values);
        if (!HoldsGame(folder)) return new(false, $"Choose the folder holding {GameProcess.ExeName} to begin.") { Choose = new[] { FolderId, RomId } };
        var rom = RomCheck.Check(values.TryGetValue(RomId, out var r) ? r.GetString() ?? "" : "");
        if (rom.Kind != RomCheck.Kind.Usa) return new(false, rom.Message) { Choose = new[] { RomId } };
        var data = DataFolder.For(folder, Text(values, DataId));
        if (data.Undecided) return new(false, "There are saves in two places: in the game folder, and in the recompdata folder RecompLauncher or Quiver uses. Pick the ones to play with on the Game page, under Settings and saves. Neither is changed or deleted.");
        var summary = new StringBuilder(rom.Message);
        if (!SamePath(data.Folder, folder)) summary.Append(" Uses the settings and saves RecompLauncher or Quiver keeps for this game.");
        summary.Append(PlaySummary(values));
        if (GbaSummary(values) is { } gba) summary.Append(' ').Append(gba);
        if (readProblem is not null) summary.Append(' ').Append(readProblem);
        return new(true, summary.ToString());
    }

    public override LaunchPlan BuildLaunchPlan(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values, bool resume)
    {
        if (resume) throw new NotSupportedException("This game has no resume.");
        var ready = CheckReady(profile, values);
        if (!ready.Ready) throw new InvalidOperationException(ready.Summary);
        var folder = FolderIn(values);
        return new(HostPlatform.Mobile ? HostPlatform.PackageRoute : Path.Combine(folder, GameProcess.ExeName), folder,
            new[] { "--no-launcher", "--rom", values[RomId].GetString()! }.Concat(DataArguments(folder, DataIn(values))).ToArray());
    }

    private string FolderIn(IReadOnlyDictionary<string, JsonElement> values) => HostPlatform.Mobile ? StartupFolder : Text(values, FolderId) ?? "";

    /// <summary>Where these values' settings and saves are: the game folder, or the data folder RecompLauncher and Quiver give the game.</summary>
    private string DataIn(IReadOnlyDictionary<string, JsonElement> values) => DataFolder.For(FolderIn(values), Text(values, DataId)).Folder;

    private static string[] DataArguments(string folder, string data) => SamePath(folder, data) ? Array.Empty<string>() : new[] { "--data-dir", data };

    /// <summary>DataIn for the saved launcher settings.</summary>
    public string CurrentData(ProfileDescriptor profile)
    {
        string? chosen = null;
        try { chosen = Text(base.ReadSettings(profile).Values, DataId); }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or JsonException) { }
        return DataFolder.For(CurrentFolder(profile), chosen).Folder;
    }

    /// <summary>The game folder in the saved launcher settings (a new one is used once it is saved).</summary>
    public string CurrentFolder(ProfileDescriptor profile)
    {
        try { return Text(base.ReadSettings(profile).Values, FolderId) ?? StartupFolder; }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or JsonException) { return StartupFolder; }
    }

    private string? CurrentRom(ProfileDescriptor profile)
    {
        try { return Text(ReadSettings(profile).Values, RomId); }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or JsonException) { return null; }
    }

    private static string? Text(IReadOnlyDictionary<string, JsonElement> values, string key) =>
        values.TryGetValue(key, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() : null;

    private static bool Same(JsonElement a, JsonElement b) => a.GetRawText() == b.GetRawText();

    public static bool SamePath(string? a, string? b)
    {
        if (string.IsNullOrEmpty(a) || string.IsNullOrEmpty(b)) return string.IsNullOrEmpty(a) && string.IsNullOrEmpty(b);
        try { return string.Equals(Path.GetFullPath(a).TrimEnd('\\', '/'), Path.GetFullPath(b).TrimEnd('\\', '/'), StringComparison.OrdinalIgnoreCase); }
        catch (Exception error) when (error is ArgumentException or NotSupportedException or PathTooLongException) { return false; }
    }

    // ---------------------------------------------------------------- music (src/bof_music.c, docs/MUSIC.md)

    public IReadOnlyList<MusicTrack> Tracks => MusicTracks.All;
    public string MusicDirectory(ProfileDescriptor profile) => Path.Combine(CurrentData(profile), MusicFolder);
    public string TrackFileName(int number) => $"bof-{number}.pcm";

    // ---------------------------------------------------------------- jukebox (src/bof_jukebox.c, docs/JUKEBOX.md)
    // The game's own --jukebox stdin mode: `rate`, `play`, PCM on stdout, loop/ended JSON on stderr, exit 2 = refusal.

    public IReadOnlyList<MusicTrack> JukeboxTracks => MusicTracks.All;

    public ProcessStartInfo? JukeboxProcess(ProfileDescriptor profile)
    {
        var folder = CurrentFolder(profile);
        if (HostPlatform.Mobile || !HoldsGame(folder) || CurrentRom(profile) is not { } rom || RomCheck.Check(rom).Kind != RomCheck.Kind.Usa) return null;
        var start = new ProcessStartInfo(Path.Combine(folder, GameProcess.ExeName)) { WorkingDirectory = folder, CreateNoWindow = true };
        foreach (var arg in new[] { "--jukebox", "--rom", rom }.Concat(DataArguments(folder, CurrentData(profile)))) start.ArgumentList.Add(arg);
        start.Environment["SDL_VIDEODRIVER"] = "dummy";
        start.Environment["SDL_AUDIODRIVER"] = "dummy";
        return start;
    }

    public string? JukeboxUnavailableReason(ProfileDescriptor profile)
    {
        if (HostPlatform.Mobile) return "The jukebox runs in the Windows and Linux versions. In the game itself, the music plays as always.";
        if (!HoldsGame(CurrentFolder(profile))) return "Choose the game folder on the Play page first.";
        var check = RomCheck.Check(CurrentRom(profile) ?? "");
        return check.Kind == RomCheck.Kind.Usa ? null : check.Message;
    }

    // ---------------------------------------------------------------- languages (src/bof_lang.c, docs/LANGUAGES.md)

    public string LanguageOptionId => NativeConfig.LanguageId;

    public IReadOnlyList<LanguageInfo> Languages(ProfileDescriptor profile)
    {
        var installed = Translations.Installed(Path.Combine(CurrentFolder(profile), LanguagesFolder), CurrentRom(profile));
        return new[] { new LanguageInfo(Translations.English, "English", true, "The game's own language.") }
            .Concat(Translations.All.Select(entry => installed.TryGetValue(entry.Code, out var file)
                ? new LanguageInfo(entry.Code, entry.Name, true, entry.Code == Translations.DefinitiveScript
                    ? $"Patch in place ({file}). A rewritten story, with new names for people, places and spells. Uses your normal English saves."
                    : entry.Code == Translations.FrenchGoddess
                    ? $"Patch in place ({file}). A rewritten story in French. Only its text is used, not its gameplay changes. Keeps its own saves."
                    : $"Patch in place ({file}). Keeps its own saves.", entry.Credit, KeepsAchievements: false)
                : new LanguageInfo(entry.Code, entry.Name, false, entry.Code == Translations.DefinitiveScript
                    ? "A rewritten story by fans. Add your Breath of Fire Definitive Edition 4.1 .ips with Add translation patch below, or use the Definitive Edition page, which sets up everything at once."
                    : "Add the .ips you downloaded with Add translation patch below.", entry.Credit, KeepsAchievements: false)))
            .ToList();
    }

    public string? PatchDirectory(ProfileDescriptor profile) => Path.Combine(CurrentFolder(profile), LanguagesFolder);

    public LanguagePatchMatch IdentifyPatch(ProfileDescriptor profile, string path)
    {
        var romPath = CurrentRom(profile);
        if (romPath is null || RomCheck.Check(romPath).Kind != RomCheck.Kind.Usa)
            throw new InvalidDataException("Choose your Breath of Fire (USA) ROM on the Game page first: a patch is checked against it.");
        var entry = Translations.Identify(RomCheck.ReadData(romPath), File.ReadAllBytes(path))
            ?? throw new InvalidDataException("This patch does not make any translation the game knows from the USA ROM (it was tried both with and without a copier header). The game takes the versions listed here; patches for the Japanese ROM, other versions or a ROM that is already patched do not work.");
        return new(entry.Code, entry.Name);
    }

    // ---------------------------------------------------------------- RetroAchievements

    public string RaClientName => "BreathOfFireCompanion";

    /// <summary>retroachievements.token beside the settings, where the game reads it.</summary>
    public IRaCredentialStore CredentialStore(ProfileDescriptor profile)
    {
        var folder = CurrentData(profile);
        return new TokenFileStore(Path.Combine(Usable(folder) ? folder : AppContext.BaseDirectory, TokenFile));
    }

    /// <summary>Game 449, for the verified USA ROM.</summary>
    public RaGameReference? GameFor(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values)
    {
        var rom = RomCheck.Check(values.TryGetValue(RomId, out var r) ? r.GetString() ?? "" : "");
        return rom.Kind == RomCheck.Kind.Usa ? new("Breath of Fire", RomCheck.RetroAchievementsGameId, rom.Identity!.Md5) : null;
    }

    /// <summary>A translation, the Definitive script, the randomizer and Archipelago turn achievements off, as in the game; nothing else does.</summary>
    public string? BlockedReason(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values) => Conflicts.AchievementsBlocked(values);

    // ---------------------------------------------------------------- controllers

    /// <summary>
    /// The twelve SNES buttons, then the game's own "Party rotate" and "Party rotate back" actions (src/bof_defx.c,
    /// config.ini [Controller] Action2Pad / Action3Pad). Those two are never fed to the game, so they cannot share a
    /// button with the SNES pad; the stick clicks are free for them by default.
    /// </summary>
    private static readonly (string Id, string Key)[] RotatePads = { ("bof.rotate", "Action2Pad"), ("bof.rotate_back", "Action3Pad") };
    private static readonly IReadOnlyList<InputActionDefinition> Actions = SnesRecompGamepadMap.SnesActions().Concat(new InputActionDefinition[]
    {
        new("bof.rotate", "Party rotate", "Party rotate", new[] { new PadBinding(PhysicalControl.RightStickPress) }, MaximumBindings: 1),
        new("bof.rotate_back", "Party rotate back", "Party rotate", new[] { new PadBinding(PhysicalControl.LeftStickPress) }, MaximumBindings: 1),
    }).Concat(ShortcutActions).ToArray();

    /// <summary>The host's pad code for one control (snesrecomp host_pad_binding.h): SDL button + 1, or 100 + 2 x axis (+1 positive).</summary>
    public static int PadCode(PhysicalControl control) => control switch
    {
        < PhysicalControl.LeftTrigger => (int)control + 1,
        PhysicalControl.LeftTrigger => 109, PhysicalControl.RightTrigger => 111,
        PhysicalControl.LeftStickLeft => 100, PhysicalControl.LeftStickRight => 101, PhysicalControl.LeftStickUp => 102, PhysicalControl.LeftStickDown => 103,
        PhysicalControl.RightStickLeft => 104, PhysicalControl.RightStickRight => 105, PhysicalControl.RightStickUp => 106, PhysicalControl.RightStickDown => 107,
        _ => 0,
    };
    public static PhysicalControl? ControlOf(int code) =>
        code <= 0 ? null : PhysicalControls.All.Cast<PhysicalControl?>().FirstOrDefault(control => PadCode(control!.Value) == code);
    public IReadOnlyList<InputActionDefinition> InputActions => Actions;
    public string ControllerConfigurationPath(ProfileDescriptor profile) => Path.Combine(DataRoot, GameId, "controllers.json");
    public IEnumerable<string> Sdl3SearchDirectories => Usable(StartupFolder) ? new[] { StartupFolder } : Array.Empty<string>();
    /// <summary>The game reads one pad map and one stick deadzone for player 1; nothing per controller, no rumble.</summary>
    public ControllerRuntimeFeatures RuntimeFeatures => new(Vibration: false, StickShaping: true, PerDeviceProfiles: false);

    /// <summary>Starts from the game's own [GamepadMap] Controls and deadzone, so the first look matches what the game does now.</summary>
    public ControllerConfiguration? ImportExisting(ProfileDescriptor profile)
    {
        var folder = CurrentData(profile);
        if (!Usable(folder)) return null;
        try
        {
            var (document, _) = new NativeFileStore(Path.Combine(folder, NativeConfig.ConfigFile)).ReadIni();
            if (document is null) return null;
            var configuration = ControllerConfiguration.CreateDefault(Actions);
            if (document.Get("GamepadMap", "Controls") is { Length: > 0 } controls)
                foreach (var (id, bindings) in SnesRecompGamepadMap.Read(StripComment(controls), SnesRecompGamepadMap.SnesActionIds()))
                    configuration.DefaultProfile.Bindings[id] = bindings;
            foreach (var (id, key) in RotatePads)
                if (document.Get("Controller", key) is { } text && int.TryParse(StripComment(text), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var code))
                    configuration.DefaultProfile.Bindings[id] = ControlOf(code) is { } control ? new() { new PadBinding(control).ToString() } : new();
            ReadShortcuts(document, configuration.DefaultProfile);
            if (Deadzone(document) is { } deadzone)
            {
                var index = configuration.Profiles.IndexOf(configuration.DefaultProfile);
                configuration.Profiles[index] = configuration.DefaultProfile with { LeftStick = configuration.DefaultProfile.LeftStick with { InnerDeadzone = deadzone } };
            }
            return configuration;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or FormatException or DecoderFallbackException or InvalidDataException) { return null; }
    }

    /// <summary>The game's deadzone as a fraction: [Controller] DeadzoneP1 (a percent) wins over [GamepadMap] GamepadDeadzone (0–32767), as in config.c.</summary>
    private static double? Deadzone(IniDocument document)
    {
        if (document.Get("Controller", "DeadzoneP1") is { } percentText && int.TryParse(StripComment(percentText), NumberStyles.None, CultureInfo.InvariantCulture, out var percent) && percent <= 100)
            return Math.Min(percent / 100.0, 0.9);
        if (document.Get("GamepadMap", "GamepadDeadzone") is { } rawText && int.TryParse(StripComment(rawText), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var raw))
            return Math.Clamp(raw / 32767.0, 0, 0.9);
        return null;
    }

    /// <summary>Writes [GamepadMap] Controls, the shortcuts and the deadzone into config.ini. Nothing else in the file changes.</summary>
    public void ExportToRuntime(ProfileDescriptor profile, ControllerConfiguration configuration)
    {
        var folder = CurrentFolder(profile);
        if (!HoldsGame(folder)) throw new InvalidOperationException($"There is no {GameProcess.ExeName} in {folder}. Set the Game folder first.");
        if (GameProcess.IsRunning(folder)) throw new InvalidOperationException("Close the game before changing controller buttons here. The game saves its own settings when it closes, which would undo these.");
        CheckBackButtons(configuration.DefaultProfile);
        var store = new NativeFileStore(Path.Combine(CurrentData(profile), NativeConfig.ConfigFile));
        var (bytes, revision) = store.Read();
        if (bytes is null) bytes = NativeConfig.DefaultConfig(folder);
        if (bytes is null) throw new InvalidOperationException("Start the game once so it creates config.ini, then change controller buttons here.");
        var document = IniDocument.FromBytes(bytes);
        var existing = document.Get("GamepadMap", "Controls") ?? "";
        // Keep the shoulder spelling the file already uses (the game writes Lb and Rb).
        var shoulderAsLb = existing.Length == 0 || existing.Contains("Lb", StringComparison.OrdinalIgnoreCase) || existing.Contains("Rb", StringComparison.OrdinalIgnoreCase);
        var profileToWrite = configuration.DefaultProfile;
        document.Set("GamepadMap", "Controls", SnesRecompGamepadMap.Write(profileToWrite, SnesRecompGamepadMap.SnesActionIds(), shoulderAsLb));
        document.Set("GamepadMap", "GamepadDeadzone", SnesRecompGamepadMap.Deadzone(profileToWrite).ToString(CultureInfo.InvariantCulture));
        // The rotate buttons: one control each; -1 is the host's "cleared" (0 would give the game's default back).
        foreach (var (id, key) in RotatePads)
            document.Set("Controller", key, (profileToWrite.BindingsFor(id).FirstOrDefault() is { Modifier: null } binding && PadCode(binding.Control) is > 0 and var code ? code : -1).ToString(CultureInfo.InvariantCulture));
        WriteShortcuts(document, profileToWrite, shoulderAsLb);
        // DeadzoneP1 overrides GamepadDeadzone, so it must say the same thing.
        document.Set("Controller", "DeadzoneP1", ((int)Math.Round(Math.Clamp(profileToWrite.LeftStick.InnerDeadzone, 0, 0.9) * 100)).ToString(CultureInfo.InvariantCulture));
        store.Write(document.ToBytes(), revision);
    }

    private static string StripComment(string value)
    {
        var cut = value.IndexOfAny(new[] { '#', ';' });
        return (cut < 0 ? value : value[..cut]).Trim();
    }

    // ---------------------------------------------------------------- saves

    /// <summary>saves\ beside the game; each translation keeps its own saves in saves\&lt;code&gt;\, which this covers.</summary>
    public IReadOnlyList<string> SaveSources(ProfileDescriptor profile) => new[] { Path.Combine(CurrentData(profile), "saves") };
    public string BackupDirectory(ProfileDescriptor profile) => Path.Combine(DataRoot, GameId, "save-backups");
}
