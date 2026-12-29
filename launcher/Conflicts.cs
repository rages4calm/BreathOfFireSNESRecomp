using System.Text.Json;

/// <summary>What the launcher shows beside a setting because of another one. <paramref name="Blocks"/>: greyed out, it has
/// no effect now; else only a note. The stored value is never changed by it.</summary>
public sealed record SettingNote(string Text, bool Blocks);

/// <summary>What the rules need to know besides the settings: which patches are in the languages folder, and whether the
/// GBA ROM is the verified one.</summary>
public sealed record InstalledFiles(IReadOnlyCollection<string> Languages, bool GbaRom);

/// <summary>
/// Every pair of settings that get in each other's way, in one place. Each rule mirrors what the game does (the source
/// file is named beside it), so the launcher says before the game starts what the game would do anyway. docs/COMPATIBILITY.md is the same
/// table for people; change both together.
/// </summary>
public static class Conflicts
{
    /// <summary>The translations that use the memory above the game's 1.5 MB, where the Definitive portraits go (bof_lang.c, BofLangExpanded).</summary>
    private static readonly HashSet<string> Expanded = new() { "fr", "it", "it-b", Translations.FrenchGoddess };

    private static string Get(IReadOnlyDictionary<string, JsonElement> values, string id) =>
        !values.TryGetValue(id, out var v) ? "" : v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : v.GetRawText();

    /// <summary>Why RetroAchievements cannot run with these settings, or null (bof_lang.c, bof_rando.c and bof_ap.c block them).</summary>
    public static string? AchievementsBlocked(IReadOnlyDictionary<string, JsonElement> values)
    {
        if (Get(values, "ap.enabled") == "on") return "Achievements are off in an Archipelago game. Turn Archipelago off to earn them.";
        if (Get(values, "rando.enabled") == "on") return "Achievements are off in a randomized game. Turn the Randomizer off to earn them.";
        var language = Get(values, NativeConfig.LanguageId);
        return language is "" or Translations.English ? null
            : language == Translations.DefinitiveScript
            ? "Achievements need the original English script; the Definitive Edition's rewritten story turns them off. The other Definitive Edition settings keep them on."
            : $"Achievements need the English game; playing in {Translations.NameOf(language)} turns them off. Choose English on the Language page to earn them.";
    }

    public static IReadOnlyDictionary<string, SettingNote> For(IReadOnlyDictionary<string, JsonElement> values, InstalledFiles files)
    {
        var notes = new Dictionary<string, SettingNote>(StringComparer.Ordinal);
        string V(string id) => Get(values, id);
        bool On(string id) => V(id) is "on" or "true";
        // The first rule for a row wins, except that greying out replaces a note.
        void Block(string text, params string[] ids) { foreach (var id in ids) if (!notes.TryGetValue(id, out var had) || !had.Blocks) notes[id] = new(text, true); }
        void Note(string text, params string[] ids) { foreach (var id in ids) notes.TryAdd(id, new(text, false)); }

        // ---- language: a chosen language without its patch plays as English
        var chosen = V(NativeConfig.LanguageId) is { Length: > 0 } code ? code : Translations.English;
        var ready = chosen == Translations.English || files.Languages.Contains(chosen);
        var language = ready ? chosen : Translations.English;
        var script = language == Translations.DefinitiveScript;
        var translation = language != Translations.English && !script;
        var name = Translations.NameOf(language);
        var hasDefinitive = files.Languages.Contains(Translations.DefinitiveScript);
        const string needsPatch = "Needs your own Definitive Edition 4.1 .ips file: press \"Set up Definitive Edition\" on this page and choose it.";

        if (!ready) Note(chosen == Translations.DefinitiveScript
            ? "Needs your own Definitive Edition 4.1 .ips file: press Add translation patch and choose it. Until then the game plays with its original script."
            : $"{Translations.NameOf(chosen)} needs its patch: press Add translation patch and choose it. Until then the game plays in English.", NativeConfig.LanguageId);
        else if (script) Note("The Definitive Edition's rewritten story. Its item, gear and enemy names come with it. RetroAchievements are off.", NativeConfig.LanguageId);
        else if (translation) Note("Keeps its own saves. RetroAchievements are off, and Definitive item, gear and enemy names are English only.", NativeConfig.LanguageId);

        // ---- Definitive Edition
        if (!hasDefinitive)
        {
            // One left on stays usable, so it can be turned off; the game shows the original meanwhile.
            if (On(NativeConfig.DeScriptId)) Note(needsPatch, NativeConfig.DeScriptId); else Block(needsPatch, NativeConfig.DeScriptId);
            if (On("play.de_art")) Note(needsPatch, "play.de_art"); else Block(needsPatch, "play.de_art");
        }
        else
        {
            if (translation) Note($"The Language is {name}. Turning this on changes it to English with the rewritten story.", NativeConfig.DeScriptId);
            else if (script) Note("RetroAchievements are off while this is on.", NativeConfig.DeScriptId);
            else if (On(NativeConfig.RetroAchievementsId)) Note("Turns RetroAchievements off while it is on. The other settings here keep them.", NativeConfig.DeScriptId);
        }
        if (script) Block("Always on with the rewritten story, which uses these names.", "play.de_names");               // bof_defx.c, BofDefxFillNames
        else if (translation) Block($"English only: no effect in {name}.", "play.de_names");
        if (hasDefinitive && Expanded.Contains(language)) Note($"In {name} the portraits stay the original's; the sprites and colours change.", "play.de_art");  // bof_definitive.c, fill_art
        var gbaFaces = V(NativeConfig.PortraitsId) == "gba" && files.GbaRom;
        if (hasDefinitive && gbaFaces) Note("Portraits is set to GBA on the Battles page, so the menus show the GBA faces. The sprites and colours change.", "play.de_art");
        if (translation) Note($"In {name} the hack's new gear and spells keep their English names.", "play.de_balance");     // bof_debalance.c, gear_name
        if (On("play.de_levels")) Block("Definitive levels brings its own EXP table for everyone, Nina included.", "fix.nina_exp");   // bof_gamedata.c
        if (On("play.de_art") && hasDefinitive && V(NativeConfig.PalettePackId) is not ("" or "off"))
            Note("Definitive art is on: colours it changed no longer match the pack, and stay as the art has them.", NativeConfig.PalettePackId);     // bof_palpack.c matches the original colours
        if (V(NativeConfig.TextPackId) is not ("" or "off") && (translation || script))
            Block("Works with the original English script only: set Language to English to use it.", NativeConfig.TextPackId);       // bof_textpack.c, load_pack
        if (On("play.uncap") && !On("play.de_balance") && !On("fix.damage_overflow"))
            Note("Recommended with Uncapped ATK: without this fix, a fighter with more than 655 ATK hits far too weakly.", "fix.damage_overflow");

        // ---- randomizer, Archipelago, achievements
        var ap = On("ap.enabled");
        var rando = On("rando.enabled") && !ap;
        if (ap)
        {
            Block("Archipelago is on and places the items itself. Turn Archipelago off to use the randomizer.",             // bof_rando.c, bof_ap.c
                "rando.enabled", "rando.seed", "rando.new_seed", "rando.preset", "rando.hidden", "rando.fishing", "rando.traps", "rando.shops");
            Note("While this is on the randomizer and RetroAchievements are off, and the game uses this room's own saves." + (language == Translations.English ? "" : " It has only been tested with the original English story."), "ap.enabled");
        }
        else if (rando) Note("While this is on RetroAchievements are off, and the game uses this seed's own saves.", "rando.enabled");
        if (V("rando.preset") != "custom") Block("Only used with Preset: Custom.", "rando.hidden", "rando.fishing", "rando.traps");
        if (rando || ap) Note((ap ? "Archipelago" : "The randomizer") + " is on: the chests" + (rando && On("rando.shops") ? " and shops it shuffles keep its items" : " it shuffles keep its items") + ". Everything else here applies.", "play.de_balance");
        if (AchievementsBlocked(values) is { } off) Block(off, NativeConfig.RetroAchievementsId);

        // ---- GBA look (bof_gbaui.c)
        if (!files.GbaRom)
        {
            const string gba = "Needs your own Breath of Fire (USA) GBA ROM: choose it under GBA ROM above.";
            foreach (var id in new[] { NativeConfig.BattleUiId, NativeConfig.PortraitsId, NativeConfig.IconsId })
                if (V(id) == "gba") Note(gba + " Until then the SNES look stays.", id); else Block(gba, id);
        }
        if (V(NativeConfig.BattleUiId) != "gba" && V(NativeConfig.PortraitsId) != "gba" && V(NativeConfig.IconsId) != "gba") Block("Only used when Battle UI, Portraits or Icons is GBA.", NativeConfig.GbaColorsId);
        if (translation && files.GbaRom && V(NativeConfig.BattleUiId) == "gba") Note($"In {name} the battle text keeps the translation's own letters.", NativeConfig.BattleUiId);

        // ---- settings that belong to another one
        if (V("video.widescreen") == "false") Block("Only used with Widescreen on.", "video.widescreen_shape", NativeConfig.BattleSidesId);
        if (V("video.integer") == "true") Block("No effect while Whole-number scaling is on.", "video.stretch");
        else if (On("video.stretch")) Block("No effect while Stretch to fill the screen is on.", "video.aspect");
        if (On("video.stretch") && V("video.widescreen") != "false") Note("With Widescreen on, the menus keep their black sides. Turn it off to stretch everything.", "video.stretch");
        if (V("video.shader").Length > 0)
        {
            Block("No effect while a Shader is on. Set Shader to None to use it.", "video.smooth_motion");                  // bof_motion.c
            if (On("video.smooth_motion")) Note("Smooth motion is off while a shader is on.", "video.shader");
        }
        if (V("video.color_filter") == "none") Block("Only used with a Colour filter on.", "video.color_filter_strength");
        if (V("audio.enabled") == "false") Block("Sound is off.", "audio.volume");
        if (V("game.rewind") == "false") Block("Rewind is off (Game page).", "key.rewind");
        if (V("battle.encounters") == "off") Block("Random battles are off.", "battle.encounter_rate");
        if (V("speedrun.timer") == "off") Block("The Speedrun timer is off.", "speedrun.start", "speedrun.splits", "speedrun.timer_corner");
        if (V("input.mouse") == "off") Block("Mouse in menus is off.", "input.mouse_pointer");
        if (V("access.tts") == "off") Block("Read dialogue aloud is off.", "access.tts_rate", "access.tts_voice");
        if (V("play.party_rotate") != "on") Block("Only used with Party rotate set to Rotate buttons (Gameplay page).", "rotate.key", "rotate.key.back");
        if (V("play.party_rotate") == "lr") Note("L and R turn the party on the field, so they no longer open their menu pages there.", "play.party_rotate");
        return notes;
    }
}
