using System.Text.Json;
using Companion.Launcher.Core;
using Companion.Launcher.Languages;

/// <summary>The Definitive Edition page: one button that adds the player's own .ips and turns everything on, one that keeps
/// the original story, and one that turns it all off. Also "Rewritten story", an On/Off row for the script that is
/// otherwise one of the Language choices, and what the conflict rules need to know about the player's files.</summary>
public sealed partial class GameAdapter
{
    public const string DefinitiveSection = "Definitive Edition";
    public const string DeSetupTitle = "Set up Definitive Edition", DeRulesTitle = "Only the gameplay, keep the original story", DeOffTitle = "Back to the original game";

    private const string DefinitiveIntro =
        "The Definitive Edition fan hack (version 4.1) is supported, its rewritten story included. Everything here is optional.\n"
        + "1. Download the Definitive Edition 4.1 patch from its own page. You need the .ips file (if it came in a .zip, extract it).\n"
        + "2. Press Set up Definitive Edition and choose that file. That turns on the story, the art and all the changes.\n"
        + "3. Press Play. Your saves carry on, and you can switch any part off below.\n"
        + "Do not patch your ROM: the game needs the original one. Without the .ips everything works except the rewritten story and the art.";

    /// <summary>The hack as a whole: every part it changed, with the choices of the shared settings that match it.</summary>
    private static readonly (string Id, string On, string Off)[] DefinitiveParts =
    {
        ("play.de_names", "on", "off"), ("play.de_balance", "on", "off"), ("play.de_levels", "on", "off"), ("play.de_field", "on", "off"),
        ("play.de_fusion", "definitive", "original"), ("play.de_ngplus", "on", "off"), ("play.shared_exp", "pool", "off"), ("play.party_rotate", "lr", "off"),
    };

    private LauncherTool[] DefinitiveTools => new[]
    {
        new LauncherTool("de-setup", DeSetupTitle,
            "Turns on everything: the rewritten story, the art, names, balance, levels, field changes, fusion order, New Game+, its shared EXP, and L and R to turn the party. Asks for your 4.1 .ips file the first time.",
            SetUpDefinitiveAsync, Section: DefinitiveSection),
        new LauncherTool("de-rules", DeRulesTitle,
            "The same without the rewritten story. No file needed, and RetroAchievements keep working. The art comes along if you have added the .ips.",
            RulesOnlyAsync, Section: DefinitiveSection),
        new LauncherTool("de-off", DeOffTitle,
            "Turns every Definitive Edition part off again. Your saves stay as they are.",
            DefinitiveOffAsync, Section: DefinitiveSection),
    };

    private bool HasDefinitivePatch(ProfileDescriptor profile) => InstalledFor(ReadSettings(profile).Values).Languages.Contains(Translations.DefinitiveScript);

    private async Task<LauncherToolResult> SetUpDefinitiveAsync(LauncherToolContext context)
    {
        if (!HasDefinitivePatch(context.Profile))
        {
            if (CurrentRom(context.Profile) is not { } rom || RomCheck.Check(rom).Kind != RomCheck.Kind.Usa)
                return LauncherToolResult.Failure("Choose your Breath of Fire (USA) ROM on the Game page first: the patch is checked against it.");
            var picked = await PickPatchAsync(context);
            try
            {
                if (picked is null) return LauncherToolResult.Failure("No file chosen, nothing was changed. No .ips? Press \"" + DeRulesTitle + "\" instead.");
                if (AddDefinitivePatch(context.Profile, picked.Value.Path) is { } problem) return LauncherToolResult.Failure(problem);
            }
            finally { if (picked is { Temporary: true } copy) TryDelete(copy.Path); }
        }
        return ApplyDefinitive(context.Profile, story: true);
    }

    private Task<LauncherToolResult> RulesOnlyAsync(LauncherToolContext context) => Task.FromResult(ApplyDefinitive(context.Profile, story: false));
    private Task<LauncherToolResult> DefinitiveOffAsync(LauncherToolContext context) => Task.FromResult(TurnDefinitiveOff(context.Profile));

    /// <summary>Copies the patch into the languages folder, or says why it is not the one.</summary>
    internal string? AddDefinitivePatch(ProfileDescriptor profile, string path)
    {
        const string wanted = "This is not the Definitive Edition 4.1 .ips. ";
        try
        {
            if (IdentifyPatch(profile, path) is { } match && match.Code != Translations.DefinitiveScript)
                return wanted + $"It is the {match.Name} translation: add that one on the Language page.";
            LanguagePatches.Add(this, profile, path);
            return null;
        }
        catch (InvalidDataException)
        {
            var name = Path.GetFileName(path);
            return wanted + (name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".7z", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".rar", StringComparison.OrdinalIgnoreCase)
                ? "It is an archive: extract it first and choose the .ips inside."
                : name.EndsWith(".sfc", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".smc", StringComparison.OrdinalIgnoreCase)
                ? "It is a ROM. Choose the .ips patch file itself; the ROM stays the original one."
                : "Other versions of the hack do not work; it has to be version 4.1.");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return "Could not add the file: " + error.Message; }
    }

    internal LauncherToolResult ApplyDefinitive(ProfileDescriptor profile, bool story)
    {
        var art = HasDefinitivePatch(profile);
        SaveDefinitive(profile, values =>
        {
            foreach (var (id, on, _) in DefinitiveParts) values[id] = OptionValue.From(on);
            if (art) values["play.de_art"] = OptionValue.From("on");
            if (story) values[NativeConfig.LanguageId] = OptionValue.From(Translations.DefinitiveScript);
            else if (values[NativeConfig.LanguageId].GetString() == Translations.DefinitiveScript) values[NativeConfig.LanguageId] = OptionValue.From(Translations.English);
        });
        return LauncherToolResult.Success(story
            ? "Definitive Edition is on, with the rewritten story. Press Play. RetroAchievements are off while the story is on."
            : "The Definitive Edition gameplay is on, with the original story" + (art ? " and the hack's art." : "."));
    }

    internal LauncherToolResult TurnDefinitiveOff(ProfileDescriptor profile)
    {
        SaveDefinitive(profile, values =>
        {
            // Shared EXP and Party rotate are settings of their own: only the hack's choice of them is taken back.
            foreach (var (id, on, off) in DefinitiveParts) if (values[id].GetString() == on) values[id] = OptionValue.From(off);
            values["play.de_art"] = OptionValue.From("off");
            if (values[NativeConfig.LanguageId].GetString() == Translations.DefinitiveScript) values[NativeConfig.LanguageId] = OptionValue.From(Translations.English);
        });
        return LauncherToolResult.Success("Every Definitive Edition part is off. The game plays as the original again.");
    }

    private void SaveDefinitive(ProfileDescriptor profile, Action<Dictionary<string, JsonElement>> change)
    {
        var current = ReadSettings(profile);
        var values = current.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone(), StringComparer.Ordinal);
        change(values);
        ApplySettings(profile, values, current.Revision);
    }

    private static void TryDelete(string path) { try { File.Delete(path); } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { } }

    private readonly record struct PickedPatch(string Path, bool Temporary);

    private async Task<PickedPatch?> PickPatchAsync(LauncherToolContext context)
    {
        const string title = "Choose your Definitive Edition 4.1 .ips file";
#if WINDOWS
        await Task.CompletedTask;
        using var dialog = new OpenFileDialog { Title = title, Filter = "IPS patches (*.ips)|*.ips|All files|*.*", CheckFileExists = true };
        return dialog.ShowDialog(context.Owner as IWin32Window) == DialogResult.OK ? new PickedPatch(dialog.FileName, false) : null;
#else
        if (context.Owner is not Avalonia.Controls.TopLevel top) return null;
        var files = await top.StorageProvider.OpenFilePickerAsync(new Avalonia.Platform.Storage.FilePickerOpenOptions { Title = title, AllowMultiple = false });
        if (files.Count == 0) return null;
        using var file = files[0];
        // Copied first: a phone's picker gives a document, not a path. The copy keeps the file's name and is deleted afterwards.
        var folder = Path.Combine(DataRoot, GameId, "patch-import");
        Directory.CreateDirectory(folder);
        var copy = Path.Combine(folder, string.Concat(Path.GetFileName(file.Name).Split(Path.GetInvalidFileNameChars())) is { Length: > 0 } name ? name : "definitive.ips");
        await using (var from = await file.OpenReadAsync())
        await using (var to = File.Create(copy))
        {
            var buffer = new byte[81920];
            for (int n; (n = await from.ReadAsync(buffer, context.CancellationToken)) > 0;)
            {
                await to.WriteAsync(buffer.AsMemory(0, n), context.CancellationToken);
                if (to.Length > LanguagePatches.MaximumBytes) break;   // no patch is this large: the check refuses it
            }
        }
        return new PickedPatch(copy, true);
#endif
    }

    // ---------------------------------------------------------------- "Rewritten story", a second handle on the language

    /// <summary>Settles the two rows on one language: whichever was changed says what it is.</summary>
    private static IReadOnlyDictionary<string, JsonElement> WithStory(IReadOnlyDictionary<string, JsonElement> before, IReadOnlyDictionary<string, JsonElement> after)
    {
        var was = Text(before, NativeConfig.LanguageId) ?? Translations.English;
        var story = Text(after, NativeConfig.DeScriptId);
        if (story is null || story == Text(before, NativeConfig.DeScriptId) || (Text(after, NativeConfig.LanguageId) ?? was) != was) return after;
        return new Dictionary<string, JsonElement>(after, StringComparer.Ordinal)
        {
            [NativeConfig.LanguageId] = OptionValue.From(story == "on" ? Translations.DefinitiveScript : Translations.English),
        };
    }

    // ---------------------------------------------------------------- greyed-out settings (Conflicts has the rules)

    public OptionAvailability CheckOptions(ProfileDescriptor profile, IReadOnlyDictionary<string, JsonElement> values)
    {
        var files = InstalledFor(values);
        var result = new OptionAvailability();
        foreach (var (id, note) in Conflicts.For(values, files))
            if (note.Blocks) result.Disable(id, note.Text); else result.Note(id, note.Text);
        // A language without its patch stays in the list, greyed. The one that is chosen has its own note instead.
        foreach (var entry in Translations.All)
            if (!files.Languages.Contains(entry.Code) && Text(values, NativeConfig.LanguageId) != entry.Code)
                result.DisableChoice(NativeConfig.LanguageId, entry.Code, "needs its .ips file");
        return result;
    }

    // ---------------------------------------------------------------- what the player has (for Conflicts)

    /// <summary>The Play page's lines about the language, the Definitive Edition and what they rule out ("" when all is the original).</summary>
    internal string PlaySummary(IReadOnlyDictionary<string, JsonElement> values)
    {
        var have = InstalledFor(values);
        var text = new System.Text.StringBuilder();
        var language = Text(values, NativeConfig.LanguageId) ?? Translations.English;
        var missing = language != Translations.English && !have.Languages.Contains(language);
        if (missing) text.Append(' ').Append(language == Translations.DefinitiveScript
            ? "The rewritten story needs your Definitive Edition 4.1 .ips (Definitive Edition page); the original story plays until then."
            : Translations.NameOf(language) + " needs its patch (Language page); the game plays in English until then.");
        // The hack's own parts, without the two shared settings, which are choices of the original game's page too.
        var parts = DefinitiveParts.Where(part => part.Id.StartsWith("play.de_", StringComparison.Ordinal)).ToArray();
        var on = parts.Count(part => Text(values, part.Id) == part.On) + (Text(values, "play.de_art") == "on" ? 1 : 0);
        var story = language == Translations.DefinitiveScript && !missing;
        if (on > 0 || story) text.Append(" Definitive Edition: ").Append(on == parts.Length + 1 ? "all changes" : $"{on} of {parts.Length + 1} changes").Append(story ? ", rewritten story." : ", original story.");
        else if (language == Translations.English) text.Append(" Definitive Edition: off (it is supported, see its page).");
        return text.ToString();
    }

    private readonly object filesGate = new();
    private (string Key, InstalledFiles Files)? files;

    /// <summary>The patches in place and whether the GBA ROM is right. Asked at every change on a page, so the answer is kept
    /// until one of those files changes.</summary>
    public InstalledFiles InstalledFor(IReadOnlyDictionary<string, JsonElement> values)
    {
        static string Stamp(string path) { var info = new FileInfo(path); return info.Exists ? $"{path}|{info.Length}|{info.LastWriteTimeUtc.Ticks}" : path + "|-"; }
        var folder = Path.Combine(FolderIn(values), LanguagesFolder);
        var rom = Text(values, RomId);
        var gba = (Text(values, NativeConfig.GbaRomId) ?? "").Trim().Trim('"');
        try
        {
            var key = string.Join("\n", (Directory.Exists(folder) ? Directory.EnumerateFiles(folder, "*.ips").Order(StringComparer.OrdinalIgnoreCase) : Enumerable.Empty<string>())
                .Append(rom ?? "").Append(gba).Where(path => path.Length > 0).Select(Stamp));
            lock (filesGate)
            {
                if (files is { } had && had.Key == key) return had.Files;
                var found = new InstalledFiles(Translations.Installed(folder, rom).Keys.ToHashSet(StringComparer.Ordinal), gba.Length > 0 && GbaRomCheck.Check(gba).Kind == GbaRomCheck.Kind.Usa);
                files = (key, found);
                return found;
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException) { return new(Array.Empty<string>(), false); }
    }
}
