using System.Globalization;
using System.Text;
using System.Text.Json;
using Companion.Launcher.Core;

/// <summary>A planned write to one game file: its bytes as read, their revision, and the new bytes.</summary>
public sealed record FileEdit(string Path, byte[]? Original, string Revision, byte[] Updated);

/// <summary>
/// The game's own settings that the launcher shows, in the files the game reads beside its executable:
/// config.ini (snesrecomp's runner/src/desktop/config.c), language.txt (src/bof_lang.c), music.txt
/// (src/bof_music.c), text_speed.txt (src/bof_text.c), run.txt (src/bof_run.c), battle_sides.txt (src/bof_widescreen.c), palette_pack.txt (src/bof_palpack.c), fieldguide_key.txt, bestiary.txt and fieldguide_window.txt (src/bof_fieldguide.c) randomizer.ini (src/bof_rando.c) and archipelago.ini (src/bof_ap.c). Only keys the game reads are listed, and only changed keys are written; comments, order,
/// unknown keys, [KeyMap] and [GamepadMap] stay exactly as they were.
/// </summary>
public static class NativeConfig
{
    public const string ConfigFile = "config.ini", LanguageFile = "language.txt", MusicFile = "music.txt", TextSpeedFile = "text_speed.txt", RunFile = "run.txt", BattleSidesFile = "battle_sides.txt";
    public const string RetroAchievementsId = "retroachievements.enabled", LanguageId = "language", OriginalMusicId = "music.original", TextSpeedId = "text.speed", RunId = "run.mode", BattleSidesId = "widescreen.battle_sides";

    private sealed record Field(string Section, string Key, OptionDefinition Option);

    private static Field Choice(string id, string page, string label, string section, string key, string fallback, string help, params (string Value, string Label)[] choices) =>
        new(section, key, new(id, page, label, OptionKind.Choice, OptionValue.From(fallback), help, Choices: choices.Select(c => new ChoiceItem(c.Value, c.Label)).ToArray()));
    private static Field Bool(string id, string page, string label, string section, string key, bool fallback, string help) =>
        new(section, key, new(id, page, label, OptionKind.Boolean, OptionValue.From(fallback), help));
    private static Field Hotkey(string id, string label, string key, string fallback, string help) =>
        new("KeyMap", key, OptionDefinition.KeyBinding(id, "Hotkeys", label, fallback, help + " Click, then press the key or key combination.", chords: true));
    private static Field Int(string id, string page, string label, string section, string key, int fallback, int min, int max, string help) =>
        new(section, key, new(id, page, label, OptionKind.Integer, OptionValue.From(fallback), help, min, max));

    private static readonly Field[] Fields =
    {
        Choice("video.fullscreen", "Display", "Window or fullscreen", "Graphics", "Fullscreen", "0",
            "Takes effect the next time the game starts. Alt+Enter switches while you play.",
            ("0", "Window"), ("1", "Fullscreen"), ("2", "Fullscreen, changing the display mode")),
        Int("video.scale", "Display", "Window size", "Graphics", "WindowScale", 3, 1, 8,
            "How many times the SNES picture's size the window opens at. Ctrl+Up and Ctrl+Down change it while you play."),
        Choice("video.aspect", "Display", "Pixel shape", "Graphics", "DisplayAspect", "4:3",
            "4:3 stretches the picture the way a TV did. 8:7 keeps every pixel square.",
            ("4:3", "4:3 (as on a TV)"), ("8:7", "8:7 (square pixels)"), ("1:1", "1:1 (square frame)")),
        Bool("video.smooth", "Display", "Smooth the picture", "Graphics", "LinearFiltering", false,
            "Blends pixel edges when the picture is enlarged. Off keeps every pixel sharp."),
        Choice("video.vsync", "Display", "Vertical sync", "Graphics", "VSync", "1",
            "Stops tearing. Also works with Smooth motion on. On a screen faster than 60 Hz it can add a very small delay. With G-Sync or FreeSync, set Frame pacing to Variable refresh instead. Adaptive lets a late frame tear rather than stutter on a 60 Hz screen; on faster screens it is the same as On.",
            ("1", "On"), ("0", "Off"), ("adaptive", "Adaptive")),
        Bool("video.widescreen", "Display", "Widescreen", "Graphics", "Widescreen", true,
            "Shows more of the map at the sides instead of black bars. Choose the shape under \"Widescreen shape\". Also in the in-game settings."),
        Choice("video.shader", "Display", "Shader", "Graphics", "Shader", "",
            "A filter over the picture: TV and arcade looks (CRT), smoothing for pixel art (HQ, xBRZ, ScaleFX), or None for clean pixels. Also in the in-game settings.",
            ("", "None"), ("assets/shaders/crt-royale.slangp", "CRT-Royale"), ("assets/shaders/crt-guest-advanced.slangp", "CRT Guest Advanced"),
            ("assets/shaders/crt-geom.slangp", "CRT Geom"), ("assets/shaders/crt-easymode.slangp", "CRT Easymode"), ("assets/shaders/crt-soft.glslp", "CRT Soft"),
            ("assets/shaders/ntsc-blargg.slangp", "NTSC (Blargg)"), ("assets/shaders/warm-composite.glslp", "Warm composite"), ("assets/shaders/lcd-grid.glslp", "LCD grid"),
            ("assets/shaders/scalefx.slangp", "ScaleFX"), ("assets/shaders/xBRZ.glslp", "xBRZ"), ("assets/shaders/HQ2x.glslp", "HQ2x"),
            ("assets/shaders/HQ3x.glslp", "HQ3x"), ("assets/shaders/HQ4x.glslp", "HQ4x"), ("assets/shaders/sharp.glslp", "Sharp")),
        Bool("video.integer", "Display", "Whole-number scaling", "Graphics", "IntegerScaling", false,
            "Enlarges the picture only by whole steps, so every pixel is the same size. Leaves a border on most screens."),
        Choice("video.pacing", "Display", "Frame pacing", "Graphics", "FramePacing", "auto",
            "How frames meet your monitor. Automatic suits every screen. Locked is the smoothest on a 60 Hz screen (measured); on 120 Hz it is untested, and on 240 Hz it stutters, so use Automatic or Variable refresh there. Variable refresh is for G-Sync and FreeSync monitors.",
            ("auto", "Automatic"), ("lock", "Locked (60 Hz screens)"), ("vrr", "Variable refresh (G-Sync, FreeSync)")),
        Bool("video.sprites", "Display", "Remove sprite flicker", "Graphics", "NoSpriteLimits", true,
            "The SNES could only show so many sprites on a line and made the rest flicker or vanish. On removes that limit."),
        Choice("video.color_filter", "Accessibility", "Colour filter", "Graphics", "ColorFilter", "none",
            "Shifts the game's colours so the ones a colour-blind player mixes up stand apart: Protanopia and Deuteranopia for red and green, Tritanopia for blue and yellow. The Simulate choices show what a player with that colour blindness sees, for checking. Menus and the on-screen messages keep their colours. Also in the in-game settings; applies at once.",
            ("none", "Off"), ("protanopia", "Protanopia (red-green)"), ("deuteranopia", "Deuteranopia (red-green)"), ("tritanopia", "Tritanopia (blue-yellow)"),
            ("protanopia-sim", "Simulate protanopia"), ("deuteranopia-sim", "Simulate deuteranopia"), ("tritanopia-sim", "Simulate tritanopia")),
        Int("video.color_filter_strength", "Accessibility", "Colour filter strength (%)", "Graphics", "ColorFilterStrength", 70, 0, 100,
            "How far the colour filter moves colours. 0 leaves them as they are. Also in the in-game settings."),
        Choice("game.turbo_speed", "Game", "Fast-forward speed", "General", "TurboSpeed", "0",
            "How fast the game runs while you hold the fast-forward key (Tab). As fast as possible depends on your computer, often ten times or more. The fixed speeds are upper limits: the higher ones can run slower than their number, depending on your computer. Also in the in-game settings; applies at once.",
            ("0", "As fast as possible"), ("2", "2x"), ("3", "3x"), ("4", "4x"), ("6", "6x"), ("8", "8x"), ("16", "16x")),
        Bool("game.rewind", "Game", "Rewind", "Rewind", "Enabled", true,
            "Press F8 to open the rewind strip and step back a few seconds. Uses some memory while you play."),
        Int("video.runahead", "Display", "Run-ahead frames", "General", "RunAhead", 0, 0, 4,
            "Cuts this many frames of input lag. 0 is off; 1 is enough for most screens. Each frame costs more processor time."),
        Bool("game.resume", "Game", "Resume where you left off", "General", "Autosave", false,
            "Quitting saves the moment into save-state slot 1, and the next start carries on from it. Uses slot 1 (F1 loads it, Shift+F1 saves it), so anything you keep there is replaced each time you quit. The game's own saves are not touched."),
        Bool("game.problem_reports", "Game", "Record for problem reports", "General", "ProblemReports", true,
            "Keeps the last 15 to 30 seconds of play in memory, so Report a problem (F9, or in the in-game settings menu) can show what led to a bug. Nothing is written until you save a report, and nothing is ever sent by the game. Off, a report still holds that moment itself."),
        Bool("audio.enabled", "Audio", "Sound", "Sound", "EnableAudio", true,
            "Off plays the game silently."),
        Int("audio.volume", "Audio", "Volume (%)", "Sound", "Volume", 100, 0, 100,
            "The game's own volume. Keypad + and - change it in 5% steps while you play."),
        Hotkey("key.turbo", "Fast-forward (hold)", "Turbo", "Tab", "Hold to run the game faster, for example through battles."),
        Hotkey("key.rewind", "Rewind", "Rewind", "F8", "Opens the rewind strip, to step back a few seconds."),
        Hotkey("key.statemenu", "Save-state menu", "SaveStateMenu", "F7", "Opens the save-state menu, with a picture of each slot. It loads and saves every slot, also those without a key."),
        Hotkey("key.report", "Report a problem", "ReportProblem", "F9", "Makes one file about what just went wrong, to send to the author. It never holds your ROM."),
        Hotkey("key.pause", "Pause", "Pause", "Shift+P", "Pauses the game."),
        Hotkey("key.pausedim", "Pause and dim", "PauseDimmed", "P", "Pauses and darkens the picture."),
        Hotkey("key.reset", "Reset", "Reset", "Ctrl+R", "Restarts the game, like the console's Reset button."),
        Hotkey("key.fullscreen", "Window or fullscreen", "Fullscreen", "Alt+Enter", "Switches between a window and fullscreen."),
        Hotkey("key.bigger", "Bigger window", "WindowBigger", "Ctrl+Up", "Makes the window one size bigger."),
        Hotkey("key.smaller", "Smaller window", "WindowSmaller", "Ctrl+Down", "Makes the window one size smaller."),
        Hotkey("key.volup", "Volume up", "VolumeUp", "Keypad +", "Raises the volume by 5%."),
        Hotkey("key.voldown", "Volume down", "VolumeDown", "Keypad -", "Lowers the volume by 5%."),
        Hotkey("key.screenshot", "Screenshot", "Screenshot", "PrintScreen", "Saves a picture of the screen."),
        Hotkey("key.perf", "Show speed", "DisplayPerf", "F", "Shows the frame rate in the title bar."),
        Hotkey("key.renderer", "Switch renderer", "ToggleRenderer", "R", "Switches between the GPU and software renderers."),
        Bool(RetroAchievementsId, "RetroAchievements", "Use RetroAchievements", "General", "RetroAchievements", true,
            "The game signs in with the saved token and awards Casual (softcore) achievements while you play. On unless you turn it off; without a sign-in it does nothing. Music packs keep it on. A translation, the Definitive Edition's rewritten story, the randomizer and Archipelago turn it off for that session."),
    };

    private static readonly OptionDefinition Language = new(LanguageId, "Language", "Language", OptionKind.Choice, OptionValue.From(Translations.English),
        "The game's language. A translation needs its patch (see the list below) and keeps its own saves; RetroAchievements work in English only. Takes effect the next time the game starts.",
        Choices: new[] { new ChoiceItem(Translations.English, "English") }.Concat(Translations.All.Select(entry => new ChoiceItem(entry.Code, entry.Name))).ToArray());

    /// <summary>The Definitive script as an On/Off row on the Definitive Edition page. It is not a setting of its own: it reads and
    /// writes the language (GameAdapter.Definitive.cs).</summary>
    public const string DeScriptId = "play.de_script";
    public static readonly OptionDefinition DeScript = new(DeScriptId, "Definitive Edition", "Rewritten story", OptionKind.Choice, OptionValue.From("off"),
        "The hack's whole new script (from War of the Goddess): all dialogue, and new names for people, places and spells. Read from your own 4.1 .ips. The same as choosing \"English, Definitive Edition script\" on the Language page. It carries on from your normal English saves. Takes effect the next time the game starts.",
        Choices: new[] { new ChoiceItem("off", "Off (original story)"), new ChoiceItem("on", "On") });

    private static readonly OptionDefinition OriginalMusic = new(OriginalMusicId, "Music", "Use original music", OptionKind.Boolean, OptionValue.From(false),
        "Play the SNES music even when a pack is imported. The pack stays in place. Takes effect the next time the game starts.");

    private static readonly OptionDefinition TextSpeed = new(TextSpeedId, "Game", "Text speed", OptionKind.Choice, OptionValue.From("original"),
        "How fast dialogue prints. Original: the game's own speed (its Message Speed option still applies). Fast: two letters per frame, twice the game's fastest. Instant: a whole page at once. You still press a button to go on. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("original", "Original"), new ChoiceItem("fast", "Fast"), new ChoiceItem("instant", "Instant") });

    private static readonly OptionDefinition Run = new(RunId, "Game", "Hold to run", OptionKind.Choice, OptionValue.From("off"),
        "Hold B while walking to move at twice the speed, like the GBA version. It uses the game's own double-speed walk, so the map stays aligned, and events keep their own pace. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("hold_b", "Hold B") });

    private static readonly OptionDefinition BattleSides = new(BattleSidesId, "Display", "Widescreen battle sides", OptionKind.Choice, OptionValue.From("art"),
        "The game draws its battle ground only 256 pixels wide. Art continues it with its own tiles. Blur fills the sides with a soft blur of it. Black leaves them black. Also in the in-game settings (BATTLE SIDES); applies at once.",
        Choices: new[] { new ChoiceItem("art", "Art"), new ChoiceItem("blur", "Blur"), new ChoiceItem("black", "Black") });

    // ---------------------------------------------------------------- palette packs (src/bof_palpack.c): palette_pack.txt, packs/<name>.txt

    public const string PalettePackId = "video.palette_pack", PalettePackFile = "palette_pack.txt", PacksFolder = "packs";

    /// <summary>The packs in the game folder's packs/ folder (palettes-*.txt are the game's own palette listings, not packs).</summary>
    public static string[] PaletteFiles(string gameFolder)
    {
        try
        {
            var dir = Path.Combine(gameFolder, PacksFolder);
            if (gameFolder.Length == 0 || !Directory.Exists(dir)) return Array.Empty<string>();
            return Directory.EnumerateFiles(dir, "*.txt").Select(Path.GetFileNameWithoutExtension).OfType<string>()
                .Where(name => !name.StartsWith("palettes-", StringComparison.OrdinalIgnoreCase)).Order(StringComparer.OrdinalIgnoreCase).Take(23).ToArray();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException) { return Array.Empty<string>(); }
    }

    /// <summary>The "Palette pack" row, its choices read from the packs folder of this game folder.</summary>
    public static OptionDefinition PalettePack(string gameFolder) => new(PalettePackId, "Display", "Palette pack", OptionKind.Choice, OptionValue.From("off"),
        "Recolours characters and enemies with a pack someone made: put its .txt file in the packs folder beside the game (see PALETTE_PACKS.md). Only the picture changes; the game, its saves and achievements are not touched. No packs come with the game. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("off", "Off") }.Concat(PaletteFiles(gameFolder).Select(name => new ChoiceItem(name, name.Replace('_', ' ')))).ToArray());

    // ---------------------------------------------------------------- text packs, a trial (src/bof_textpack.c): text_pack.txt, languages/<name>.tsv

    public const string TextPackId = "game.text_pack", TextPackFile = "text_pack.txt", TextPacksFolder = "languages";

    public static string[] TextPackFiles(string gameFolder)
    {
        try
        {
            var dir = Path.Combine(gameFolder, TextPacksFolder);
            if (gameFolder.Length == 0 || !Directory.Exists(dir)) return Array.Empty<string>();
            return Directory.EnumerateFiles(dir, "*.tsv").Select(Path.GetFileNameWithoutExtension).OfType<string>().Order(StringComparer.OrdinalIgnoreCase).Take(23).ToArray();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException) { return Array.Empty<string>(); }
    }

    /// <summary>The "Text pack (trial)" row, its choices read from the languages folder.</summary>
    public static OptionDefinition TextPack(string gameFolder) => new(TextPackId, "Language", "Text pack (trial)", OptionKind.Choice, OptionValue.From("off"),
        "Story dialogue in a script the game's own letters cannot show, such as Chinese. Put the pack's .tsv file and a font (.ttf, .otf or .ttc) you trust in the languages folder (see TEXT_PACKS.md). Lines the pack does not have, and menus and battles, stay English. Needs the Language set to English. None come with the game. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("off", "Off") }.Concat(TextPackFiles(gameFolder).Select(name => new ChoiceItem(name, name))).ToArray());

    /// <summary>Battle options from src/bof_assist.c: each is one word in its own file beside the game.</summary>
    private sealed record WordOption(OptionDefinition Option, string File);

    private static ChoiceItem[] Multipliers(params string[] values) => values.Select(v => new ChoiceItem(v, v switch { "0.25" => "1/4x", "0.5" => "1/2x", "max" => "Max", _ => v + "x" })).ToArray();

    private static readonly WordOption[] Assists =
    {
        new(new("video.widescreen_shape", "Display", "Widescreen shape", OptionKind.Choice, OptionValue.From("fit"),
            "Fit fills your window or screen, whatever its shape. Or pick a fixed shape: 16:9 (most TVs and monitors), 21:9 or 32:9 (ultrawide). Also in the in-game settings.",
            Choices: new[] { new ChoiceItem("fit", "Fit the screen"), new ChoiceItem("16:9", "16:9"), new ChoiceItem("21:9", "21:9"), new ChoiceItem("32:9", "32:9") }), "widescreen.txt"),
        new(new("video.stretch", "Display", "Stretch to fill the screen", OptionKind.Choice, OptionValue.From("off"),
            "Stretches the picture to fill the whole screen, so everything looks wider. Turn Widescreen off as well: with it on, the menus keep their own black sides. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "stretch.txt"),
        new(new("video.smooth_motion", "Display", "Smooth motion", OptionKind.Choice, OptionValue.From("off"),
            "For screens faster than 60 Hz (75, 120, 144, 240 Hz and variable refresh). The game still runs 60 frames a second; between two of them the picture is drawn again with the map and the characters part of the way along, so walking glides instead of juddering. Nothing is blended or invented. It shows each frame one frame later, about 17 ms more input lag; Run-ahead frames 1 cancels that. Battles, menus and doors are shown as they are. No effect on a 60 Hz screen or while a shader is on. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "smooth_motion.txt"),
        new(new("battle.encounters", "Battles", "Random battles", OptionKind.Choice, OptionValue.From("on"),
            "Off: no random battles, for when you just want to get somewhere. Boss and story battles still happen. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "encounters.txt"),
        new(new("battle.encounter_rate", "Battles", "Encounter rate", OptionKind.Choice, OptionValue.From("1"),
            "How often random battles come. 1x is the original, 1/4x a quarter as many. The first steps after a battle stay safe. Also in the in-game settings; applies at once.",
            Choices: Multipliers("0.25", "0.5", "1", "2", "4", "8", "16")), "encounter_rate.txt"),
        new(new("battle.speed", "Battles", "Battle speed", OptionKind.Choice, OptionValue.From("1"),
            "How fast attacks, spells and enemy turns play out. Battle menus and messages keep their normal speed, and nothing outside battles changes. The music follows Music while fast-forwarding, on the Game page. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("1", "Normal"), new ChoiceItem("2", "2x"), new ChoiceItem("3", "3x"), new ChoiceItem("4", "4x") }), "battle_speed.txt"),
        new(new("battle.exp", "Battles", "EXP multiplier", OptionKind.Choice, OptionValue.From("1"),
            "Multiplies the EXP from every battle (the GBA version gives 2x). Max: every battle gives the most the game allows, 9999 (19999 with Definitive balance on). Also in the in-game settings; applies at once.",
            Choices: Multipliers("1", "2", "3", "4", "8", "16", "max")), "exp.txt"),
        new(new("battle.boss_exp", "Battles", "Boss EXP multiplier", OptionKind.Choice, OptionValue.From("same"),
            "The EXP multiplier for boss fights only. Bosses come just as often when you turn the encounter rate down, so 1x here keeps them from giving too much EXP. Same as EXP: bosses use the setting above. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("same", "Same as EXP") }.Concat(Multipliers("1", "2", "3", "4", "8", "16", "max")).ToArray()), "boss_exp.txt"),
        new(new("battle.gold", "Battles", "Gold multiplier", OptionKind.Choice, OptionValue.From("1"),
            "Multiplies the gold from every battle (the GBA version gives 3x). The game still caps one battle at 9999. Also in the in-game settings; applies at once.",
            Choices: Multipliers("1", "2", "3", "4", "8", "16")), "gold.txt"),
        new(new("battle.drops", "Battles", "Drop rate multiplier", OptionKind.Choice, OptionValue.From("1"),
            "Multiplies the chance that an enemy leaves an item. 1x is the original, from under 1% to about 13%. Still only the last enemy defeated in a battle can leave one, and its rare item stays the rarer of the two. The Field Guide shows the chances with this counted in. Also in the in-game settings; applies at once.",
            Choices: Multipliers("1", "2", "3", "4", "8", "16")), "drop_rate.txt"),
        new(new("battle.god_mode", "Battles", "God mode", OptionKind.Choice, OptionValue.From("off"),
            "A cheat: nothing hurts the party, and HP and AP are always full, in battle and outside. Sleep and the like still work. It does nothing in the fight the story needs you to lose. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "god_mode.txt"),
        new(new("battle.max_stats", "Battles", "Max stats", OptionKind.Choice, OptionValue.From("off"),
            "A cheat: everyone in the party has the highest ATK, DEF, ACT, INT and FATE. HP and AP stay as they are. Off gives your own stats back. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "max_stats.txt"),
        new(new("game.ff_music", "Game", "Music while fast-forwarding", OptionKind.Choice, OptionValue.From("normal"),
            "Normal tempo: music and sound effects keep their own speed, with no gaps, while the game runs fast; a new song starts as the game reaches it. Sped up: the original sound, chopped up at speed. Mute: silence while you fast-forward. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("normal", "Normal tempo"), new ChoiceItem("original", "Sped up (original)"), new ChoiceItem("mute", "Mute") }), "ff_music.txt"),
        new(new("stats.enabled", "Game", "Lifetime stats", OptionKind.Choice, OptionValue.From("on"),
            "Counts battles won, fled and lost, enemies defeated, the biggest hit, fish caught, steps, gold won and play time, for each save and in total. Kept in saves\\save.stats; the game's own saves are not touched. Shown in the in-game settings (Esc).",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "stats.txt"),
        new(new("speedrun.timer", "Speedrun", "Speedrun timer", OptionKind.Choice, OptionValue.From("off"),
            "Times a run in real time and game time (the game's own frames, 60.0988 a second, lag included, the Esc menu excluded), with splits, best segments and a personal best kept in the speedrun folder. The time shows over the game in the corner set by Timer on screen, and in the in-game settings. A save state or rewind during a run makes it a practice run, which never sets a record; a console reset does not.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("rta", "Real time"), new ChoiceItem("igt", "Game time"), new ChoiceItem("both", "Both") }), "timer.txt"),
        new(new("speedrun.start", "Speedrun", "Timer starts on", OptionKind.Choice, OptionValue.From("newgame"),
            "New game: when a new game begins. Load a save: when a saved game is loaded.",
            Choices: new[] { new ChoiceItem("newgame", "New game"), new ChoiceItem("load", "Load a save") }), "timer_start.txt"),
        new(new("speedrun.splits", "Speedrun", "Splits", OptionKind.Choice, OptionValue.From("bosses"),
            "All bosses: a split for every boss, in any order, ending on the last Goddess phase. Your own list: speedrun\\splits.json (copy speedrun\\splits.example.json and edit it; events are boss:XX by battle script and map:XXX by map).",
            Choices: new[] { new ChoiceItem("bosses", "All bosses"), new ChoiceItem("file", "Your own list (splits.json)") }), "splits.txt"),
        new(new("speedrun.timer_corner", "Speedrun", "Timer on screen", OptionKind.Choice, OptionValue.From("top-right"),
            "Where the running timer shows over the game: real time and/or game time as chosen above, the last split reached, and PRACTICE for a practice run. Off: it still times, and shows in the in-game settings. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("top-right", "Top right"), new ChoiceItem("top-left", "Top left"), new ChoiceItem("bottom-right", "Bottom right"), new ChoiceItem("bottom-left", "Bottom left"), new ChoiceItem("off", "Off") }), "timer_corner.txt"),
        new(new("menu.compare", "Menus", "Shop: compare gear", OptionKind.Choice, OptionValue.From("on"),
            "In an equipment shop, a small table in the shop window shows how the highlighted item changes ATK (weapons), DEF (armour) or the stat an accessory moves, for every party member who can equip it; E means already worn. Worked out with the game's own stat rules. In a wide enough widescreen it sits in the right margin and adds ACT. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "menu_compare.txt"),
        new(new("menu.exp_next", "Menus", "Status: EXP to next level", OptionKind.Choice, OptionValue.From("on"),
            "Adds a NEXT row to the status sheet (ST): the EXP still needed for the next level, from the same table the game levels by (Nina's smooth curve when that fix is on). Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "menu_exp.txt"),
        new(new("menu.spell", "Menus", "Magic: spell info", OptionKind.Choice, OptionValue.From("off"),
            "Under the magic list: whether the highlighted spell hits one target or all, its element and whether it works in the field, in battle or both. The game already shows its AP. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "menu_spell.txt"),
        new(new("menu.owned", "Menus", "Shop: items owned", OptionKind.Choice, OptionValue.From("off"),
            "In a shop, how many of the highlighted item you already have (in the bag and worn), and how many are in storage. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "menu_owned.txt"),
        new(new("menu.equip", "Menus", "Equip: compare gear", OptionKind.Choice, OptionValue.From("on"),
            "On the Equip screen, with the cursor on a weapon, armour or accessory the member can wear, each stat it changes (ATK, DEF, ACT, INT, FATE) shows its gain or loss beside the stat, so you never have to equip and unequip to compare. Worked out with the game's own stat rules; a two-handed weapon counts the shield it takes off. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "menu_equip.txt"),
        new(new("menu.take_off", "Menus", "Equip: take off gear", OptionKind.Choice, OptionValue.From("off"),
            "On: on the Equip screen you can take off a weapon, shield, armour or helmet. Pick an empty place in the item list, move the slot cursor up to the piece and press A; it goes into the empty place. The original does this for the two Etc. slots only. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "menu_takeoff.txt"),
        new(new("menu.acc_help", "Menus", "Help: effect lines", OptionKind.Choice, OptionValue.From("on"),
            "In the item menu's ? help, an accessory whose effect the game applies but never states gets one extra line with it, for example ATK +10 (Sash), +1 HP each step (LoveBR) or halved encounters when worn by the lead (SilverBR). Only effects checked in the game's own code are shown; others get no line. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "menu_acchelp.txt"),
        new(new("battle.enemy_hp", "Battles", "Enemy HP", OptionKind.Choice, OptionValue.From("off"),
            "A bar under each enemy you can see shows its HP, falling as the game takes the damage off. Bar and numbers adds the HP under it. Enemies that have not appeared, or are hidden, get no bar. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("bar", "Bar"), new ChoiceItem("numbers", "Bar and numbers") }), "enemy_hp.txt"),
        new(new("input.mouse", "Game", "Mouse in menus", OptionKind.Choice, OptionValue.From("off"),
            "Point at an item in the game's own menus (field menu, items, magic, equipment, status, order, shops, battle commands, items and targets, Yes/No questions) to move its cursor there; left click picks it, right click goes back, the wheel scrolls. The mouse presses the game's buttons for you, so everything works as with a pad, and any pad or key press takes over at once. Starts only once you move the mouse. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "mouse.txt"),
        new(new("input.mouse_pointer", "Game", "Mouse pointer", OptionKind.Choice, OptionValue.From("auto"),
            "Auto-hide: the pointer shows over the picture while you move the mouse and hides after 3 seconds. Shown: always over the picture. Hidden: never (the game's own cursor shows where you are). Also in the in-game settings.",
            Choices: new[] { new ChoiceItem("auto", "Auto-hide"), new ChoiceItem("shown", "Shown"), new ChoiceItem("hidden", "Hidden") }), "mouse_pointer.txt"),
        new(new("input.confirm", "Game", "Confirm button", OptionKind.Choice, OptionValue.From("b"),
            "Which face button confirms on a controller (menus, dialogue, the Field Guide and the in-game settings). B (Nintendo layout): the right button confirms and the bottom one cancels, as on a Super Nintendo pad; this is the original. A (Xbox layout): the bottom button, labelled A on an Xbox pad, confirms and the right one cancels. It swaps whatever you set for SNES A and SNES B on the Controllers page, which stays as you made it; the keyboard is unchanged. On-screen prompts name the SNES button, which then matches the letter on your pad. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("b", "B (Nintendo layout)"), new ChoiceItem("a", "A (Xbox layout)") }), "confirm_button.txt"),
        new(new("game.fieldguide_key", "Hotkeys", "Field Guide key", OptionKind.Choice, OptionValue.From("m"),
            "Opens the Field Guide while you play: a map of every room you have walked, the world map with the places you have reached, and a bestiary. It pauses the game; press the key again, Esc or B to close. A pad button can open it too: bind \"Field guide\" in the in-game controls settings. On a touch screen: the three dots, then Field Guide. The map is kept beside each save (saves\\save.srm.fieldguide) and inside save states.",
            Choices: new[] { new ChoiceItem("m", "M"), new ChoiceItem("n", "N"), new ChoiceItem("g", "G"), new ChoiceItem("j", "J"), new ChoiceItem("k", "K"), new ChoiceItem("off", "None") }), "fieldguide_key.txt"),
        new(new("game.bestiary", "Game", "Bestiary details", OptionKind.Choice, OptionValue.From("defeated"),
            "Once defeated: an enemy's HP, rewards and drops show after you have beaten it once; before that, only its name and where it lives. Always: show them as soon as you meet it. Also in the in-game settings.",
            Choices: new[] { new ChoiceItem("defeated", "Once defeated"), new ChoiceItem("always", "Always") }), "bestiary.txt"),
        new(new("game.fieldguide_window", "Game", "Field Guide map window", OptionKind.Choice, OptionValue.From("off"),
            "On: the Field Guide map also opens in a window of its own beside the game, and follows you as you walk. In that window, Tab changes page (map, world, bestiary), Z zooms, the arrow keys move and Home centres. Also in the in-game settings.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "fieldguide_window.txt"),
        new(new("access.tts", "Accessibility", "Read dialogue aloud", OptionKind.Choice, OptionValue.From("off"),
            "Reads each page of dialogue aloud with a Windows voice once the page is complete. The game never waits for the voice. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "tts.txt"),
        new(new("access.tts_rate", "Accessibility", "Speech rate", OptionKind.Choice, OptionValue.From("normal"),
            "How fast the voice reads. Also in the in-game settings.",
            Choices: new[] { new ChoiceItem("slow", "Slow"), new ChoiceItem("normal", "Normal"), new ChoiceItem("fast", "Fast"), new ChoiceItem("fastest", "Fastest") }), "tts_rate.txt"),
        new(new("access.tts_voice", "Accessibility", "Voice", OptionKind.Choice, OptionValue.From("default"),
            "The Windows voices installed on this computer. Default: the voice chosen in Windows' speech settings. Also in the in-game settings.",
            Choices: Voices.Choices()), "tts_voice.txt"),
        new(new("access.tts_captions", "Accessibility", "Dialogue captions", OptionKind.Choice, OptionValue.From("off"),
            "Shows each completed page of dialogue again in large plain capitals at the top of the picture, with or without the voice. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "tts_captions.txt"),
        new(new("access.wave", "Accessibility", "Screen wave effects", OptionKind.Choice, OptionValue.From("on"),
            "The rippling picture in the underwater places (Prima, the Ocean Floor, the Undersea Volcano), the misty forest and the lava rooms, Arad with the Definitive field changes, and the wobble some story scenes use. Off holds the picture still, for players who get motion sick; nothing else changes. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") }), "wave.txt"),
        new(new("access.flash", "Accessibility", "Reduce flashing", OptionKind.Choice, OptionValue.From("off"),
            "On: when a spell, a hit or a story scene flashes the screen, the picture is dimmed so it brightens slowly instead. It lowers the risk for photosensitive players, but it cannot promise that the game is safe: small flashing areas stay. Nothing else changes. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "flash.txt"),
        new(new("items.full_bag", "Game", "Full bag from the start", OptionKind.Choice, OptionValue.From("off"),
            "On: the bag holds 64 items from the start. The original allows 48 until Ox joins. Saves stay compatible: a save made with this on and loaded with it off keeps every item, and the extra slots show again once Ox joins. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "full_bag.txt"),
        new(new("items.auto_sort", "Game", "Auto-sort items", OptionKind.Choice, OptionValue.From("off"),
            "On: whenever the field menu or a shop opens, the bag is sorted the game's way (items, then weapons, then armour, each in the game's own order) and stacks of the same item are merged, 9 at most. Nothing is ever added or lost, key items included. To sort only once, use SORT ITEMS NOW in the in-game settings (Esc) while walking or with the menu bar open. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "bag_sort.txt"),
        new(new("fix.nina_exp", "Bug fixes", "Nina's EXP curve", OptionKind.Choice, OptionValue.From("original"),
            "A design choice, not a recovered original. Nina needs 513,000 EXP for level 47 after small steps before it. Smooth spreads that over levels 22 to 46, so she levels more slowly in mid-game and hits no wall. Her EXP is never changed, so saves are safe. See BUGFIXES.md. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("original", "Original"), new ChoiceItem("smooth", "Smooth") }), "nina_exp.txt"),
        new(new("fix.damage_overflow", "Bug fixes", "High ATK damage", OptionKind.Choice, OptionValue.From("off"),
            "Bug fix. The damage sum keeps only part of ATK x 100, so a fighter with 656 ATK or more (a zombie in battle doubles ATK) hits far too weakly. On: those hits count as 655 ATK instead of wrapping. Nothing changes below 656. See BUGFIXES.md. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "fix_damage_overflow.txt"),
        // ---- gameplay switches (src/bof_defx.c), one word file each
        new(new("play.shared_exp", "Gameplay", "Shared EXP", OptionKind.Choice, OptionValue.From("off"),
            "A design choice. The original splits a battle's EXP evenly between the living members, the reserve included. Whole amount: every member gets the whole amount, so the party levels much faster. Definitive pool (as in the Definitive Edition hack): after each battle every member, reserve included, ends with the party's highest EXP plus this battle's share, so nobody falls behind; level-ups happen as usual. Dialogue is unchanged and saves stay compatible. See BUGFIXES.md and DEFINITIVE.md. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "Whole amount"), new ChoiceItem("pool", "Definitive pool") }), "shared_exp.txt"),
        new(new("play.uncap", "Gameplay", "Uncapped damage and ATK/DEF", OptionKind.Choice, OptionValue.From("off"),
            "A design choice. On: a hit can do up to 9,999 damage instead of 999, and ATK and DEF can reach 999 instead of 511. HP, AP and the other stats keep their limits. Saves stay compatible. See BUGFIXES.md. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "uncap.txt"),
        new(new("play.party_rotate", "Gameplay", "Party rotate", OptionKind.Choice, OptionValue.From("off"),
            "Rotate buttons: on the field, the Party rotate button sends the leader to the back of the front row and the next member leads; Party rotate back turns the other way. They are your own buttons, not the game's: R3 and L3 (the stick clicks) on a controller, E and Q on the keyboard. Change them on the Controllers page and under Keyboard. Start, L and R keep their own uses (Start opens the map on the world map). L and R (as in the Definitive Edition hack and the GBA version): R rotates forward and L back, and those two buttons no longer open their menu pages. Your button setup is not changed. Dialogue is unchanged and saves stay compatible. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "Rotate buttons (R3 / L3, E / Q)"), new ChoiceItem("lr", "L and R") }), "party_rotate.txt"),
        new(new("game.quit_pad", "Game", "Quit with controller", OptionKind.Choice, OptionValue.From("off"),
            "Hold Select and Start together for one second while playing to close the game. It does not ask first: progress since your last save is lost, unless Resume where you left off is on. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("select_start", "Hold Select+Start") }), "quit_pad.txt"),
        new(new("play.de_names", "Definitive Edition", "Definitive item, gear and enemy names", OptionKind.Choice, OptionValue.From("off"),
            "On: items, gear and enemies use the names from the Definitive Edition hack (Antdt becomes Antidote, BronzSD becomes a sword icon and Long, Slime becomes Goo). Lists show full names next to the count. Dialogue, places and characters keep their original names. English only. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_names.txt"),
        // ---- Definitive Edition gameplay switches (src/bof_definitive.c), one word file each; see DEFINITIVE.md
        new(new("play.de_balance", "Definitive Edition", "Definitive balance", OptionKind.Choice, OptionValue.From("off"),
            "As in the Definitive Edition hack. On: its battle and gear balance. Attacks hit harder (x1.3) and each enemy has its own weaknesses and resistances to elements, some even absorb them; Wisdom (INT) boosts attack spells; the casters get the hack's spell lists and AP costs, and Bo and Ox learn spells by level; enemy stats, weapons and armour use the hack's numbers, with its new gear in shops, five chests and the flea market; gear gets the hack's effects (two-hit weapons, Spirit ring halves AP costs, Ivory charm halves magic and blocks death, Light bangle cures status); dragon breaths cost AP and Ryu turns back when it runs out; Ryu learns five healing spells for the field (his Magic menu there lists them instead of his dragons) and Gobi can use his sea abilities in any battle. ATK can reach 999 and DEF 655 (999 with stat uncap on). Dialogue and spell names are unchanged and saves stay compatible. Also in the in-game settings; applies at once, except that a member's ATK and DEF from gear update the next time their equipment changes.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_balance.txt"),
        new(new("play.de_levels", "Definitive Edition", "Definitive levels", OptionKind.Choice, OptionValue.From("off"),
            "As in the Definitive Edition hack. On: its EXP table, where high levels come much sooner; its stat growth, where most members gain less per level; and members who join later start at higher levels, with the EXP that level needs. Levels and stats you already have stay as they are. Turned off again, a member needs the original's EXP for the next level, which can be a long way. The Nina EXP fix has no effect while this is on. Dialogue is unchanged and saves stay compatible. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_levels.txt"),
        new(new("play.de_field", "Definitive Edition", "Definitive field changes", OptionKind.Choice, OptionValue.From("off"),
            "As in the Definitive Edition hack. On: Warp can take you to Prima once you have been there and also works on the Ocean Floor; Karn can walk through woods in any fusion that has Bo in it; Arad and Prima's buildings get the underwater ripple; Prima has no torches; the desert's bad tiles are fixed; Camlon's rubble clears once the frog is beaten, so you can walk straight out; and the D.Heart and B.Parts no longer need a trip back to Scande. A save that has visited Romero's basement shows Prima in the Warp list straight away. Dialogue is unchanged and saves stay compatible. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_field.txt"),
        new(new("play.de_fusion", "Definitive Edition", "Karn fusion order", OptionKind.Choice, OptionValue.From("original"),
            "Definitive (as in the Definitive Edition hack): Karn's first two fusions swap places, so the one learned first is Debo and the second Shin. Each keeps its own name, look, members and abilities in the field and in battle. Change it while Karn is not fused. Dialogue is unchanged and saves stay compatible. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("original", "Original"), new ChoiceItem("definitive", "Definitive") }), "de_fusion.txt"),
        new(new("play.de_ngplus", "Definitive Edition", "Continue after the ending", OptionKind.Choice, OptionValue.From("off"),
            "As in the Definitive Edition hack. On: when the ending finishes you are back in Drogen instead of the title screen, with your party, levels, items and gold, and can keep playing and save as usual. Dialogue is unchanged and saves stay compatible. Also in the in-game settings; applies at once.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_ngplus.txt"),
        new(new("play.de_art", "Definitive Edition", "Definitive art", OptionKind.Choice, OptionValue.From("off"),
            "As in the Definitive Edition hack. On: its character portraits, sprite touch-ups and colours. They are read from your own copy of the hack: press Set up Definitive Edition above, or add its version 4.1 .ips on the Language page. Without the file the original art stays. With a translation that fills the extra cartridge space, the portraits stay the original's. Saves stay compatible. Also in the in-game settings; applies at once, and a screen that is already open changes when you open it again.",
            Choices: new[] { new ChoiceItem("off", "Off (original)"), new ChoiceItem("on", "On") }), "de_art.txt"),
    };

    // ---------------------------------------------------------------- the GBA battle UI (src/bof_gbaui.c): gba_rom.txt, battle_ui.txt, gba_colors.txt

    public const string GbaRomId = "battle.gba_rom", GbaRomFile = "gba_rom.txt", BattleUiId = "battle.ui", BattleUiFile = "battle_ui.txt";
    public const string GbaColorsId = "battle.gba_colors", GbaColorsFile = "gba_colors.txt";
    public const string PortraitsId = "battle.portraits", PortraitsFile = "portraits.txt";
    public const string IconsId = "battle.icons", IconsFile = "icons.txt";

    /// <summary>The player's own GBA ROM: its full path on one line of gba_rom.txt (UTF-8). Checked by <see cref="GbaRomCheck"/>.</summary>
    private static readonly OptionDefinition GbaRom = OptionDefinition.FilePath(GbaRomId, "Battles", "GBA ROM (optional)", "", PathPicker.File("GBA ROMs", "gba"),
        "Optional, for the GBA battle UI: the full path to your own Breath of Fire (USA) Game Boy Advance ROM. The game reads the battle panels' art from it each time it starts, in memory; nothing is copied, changed or stored. Only the USA ROM (game code ABFE) is accepted. Press Check GBA ROM below to see whether it is verified. Also in the in-game settings.");

    private static readonly OptionDefinition BattleUi = new(BattleUiId, "Battles", "Battle UI", OptionKind.Choice, OptionValue.From("snes"),
        "SNES: the game's own battle boxes. GBA: the party's status panels from the Game Boy Advance version (portraits, gold HP and AP numbers, red and green bars) along the bottom of the battle screen. Needs your own Breath of Fire (USA) GBA ROM, set above and verified; until then it stays on SNES. Only the picture changes: controls, menus and the game are the same. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("snes", "SNES"), new ChoiceItem("gba", "GBA (needs your GBA ROM)") });

    private static readonly OptionDefinition Portraits = new(PortraitsId, "Battles", "Portraits", OptionKind.Choice, OptionValue.From("snes"),
        "SNES: the game's own faces. GBA: the party's faces in the menus (the party list, Equip, Magic, ST, Order and Swap) are the Game Boy Advance version's, drawn in the same place and size as the SNES ones, so nothing else on the screen changes. Works with either Battle UI (the GBA battle panels always use the GBA faces). Needs your own Breath of Fire (USA) GBA ROM, set above and verified; until then it stays on SNES. GBA colours below applies to them. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("snes", "SNES"), new ChoiceItem("gba", "GBA (needs your GBA ROM)") });

    private static readonly OptionDefinition Icons = new(IconsId, "Battles", "Icons", OptionKind.Choice, OptionValue.From("snes"),
        "SNES: names only, as in the original (with Definitive names, gear keeps the hack's own small icons). GBA: items, weapons, armour, spells and dragons get the Game Boy Advance version's icons in every list: the bag, shops, Equip, Magic and battle. With Battle UI on GBA, battles also say what the chosen spell does (in English, and not with Definitive balance, which changes the spells). Needs your own Breath of Fire (USA) GBA ROM, set above and verified; until then it stays on SNES. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("snes", "SNES"), new ChoiceItem("gba", "GBA (needs your GBA ROM)") });

    private static readonly OptionDefinition GbaColors = new(GbaColorsId, "Battles", "GBA colours", OptionKind.Choice, OptionValue.From("corrected"),
        "For Battle UI, Portraits and Icons on GBA. The GBA's art was made for its unlit, non-backlit screen, so on a modern monitor its colours can look bright and saturated. Corrected (default): a standard GBA screen colour correction, softer and warmer (gold frames turn tan, blue windows turn teal). As on the GBA: the ROM's colours unchanged. Only the GBA panels, faces and icons change, never the SNES picture. Also in the in-game settings; applies at once.",
        Choices: new[] { new ChoiceItem("corrected", "Corrected"), new ChoiceItem("gba", "As on the GBA") });

    // ---------------------------------------------------------------- the randomizer (src/bof_rando.c): randomizer.ini [Randomizer]

    public const string RandomizerFile = "randomizer.ini";
    private const string RandoSection = "Randomizer";
    private static readonly ChoiceItem[] OnOffItems = { new("on", "On"), new("off", "Off") };

    /// <summary>The randomizer's rows, with the key each one has in randomizer.ini.</summary>
    private static readonly (OptionDefinition Option, string Key)[] Rando =
    {
        (new("rando.enabled", "Randomizer", "Randomizer", OptionKind.Choice, OptionValue.From("off"),
            "On shuffles the items in chests, drawers and hidden spots for a new game. Key items and story items never move, so every seed can be finished. Each seed keeps its own saves, and its spoiler log (spoiler.txt) sits beside them in saves/rando/<hash>. Achievements are off while it is on. Takes effect the next time the game starts.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "Enabled"),
        (new("rando.seed", "Randomizer", "Seed", OptionKind.Text, OptionValue.From(""),
            "Any text. The same seed with the same options gives the same game on every computer, so you can race a friend. Left empty, the game picks one and writes it here."), "Seed"),
        (new("rando.new_seed", "Randomizer", "Next start", OptionKind.Choice, OptionValue.From("keep"),
            "New random seed: the game picks a fresh seed when it next starts, writes it in Seed above and goes back to Use this seed.",
            Choices: new[] { new ChoiceItem("keep", "Use this seed"), new ChoiceItem("new", "New random seed") }), "NewSeed"),
        (new("rando.preset", "Randomizer", "Preset", OptionKind.Choice, OptionValue.From("standard"),
            "Standard: chests, drawers, trapped chests and hidden spots. Chests only: no hidden spots. Everything: also the four fishing spots that hold Dragon gear. Custom: the three rows below.",
            Choices: new[] { new ChoiceItem("standard", "Standard"), new ChoiceItem("chests", "Chests only"), new ChoiceItem("everything", "Everything"), new ChoiceItem("custom", "Custom") }), "Preset"),
        (new("rando.hidden", "Randomizer", "Hidden spots (Custom)", OptionKind.Choice, OptionValue.From("on"),
            "With the Custom preset: shuffle the items you find by searching walls, bookshelves and the ground.", Choices: OnOffItems), "Hidden"),
        (new("rando.fishing", "Randomizer", "Fishing spots (Custom)", OptionKind.Choice, OptionValue.From("off"),
            "With the Custom preset: shuffle the Dragon gear from the four secret fishing spots. A fishing spot never gets a gold bag.", Choices: OnOffItems), "Fishing"),
        (new("rando.traps", "Randomizer", "Trapped chests (Custom)", OptionKind.Choice, OptionValue.From("on"),
            "With the Custom preset: shuffle trapped chests too. The trap still springs, then the chest gives its new item.", Choices: OnOffItems), "Traps"),
        (new("rando.shops", "Randomizer", "Shops", OptionKind.Choice, OptionValue.From("off"),
            "On shuffles what the shops sell, with any preset: items among the item shops, weapons and armour among the equipment shops. Prices stay each item's own, no shop sells the same thing twice, and the rods, bait and G.Bar stay where they are.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "Shops"),
    };

    // ---------------------------------------------------------------- Archipelago (src/bof_ap.c): archipelago.ini [Archipelago]

    public const string ArchipelagoFile = "archipelago.ini";
    private const string ApSection = "Archipelago";
    /// <summary>Shown in the password row when one is stored: the password itself is never read back into the window.</summary>
    public const string ApPasswordStored = "(saved)";

    private static readonly (OptionDefinition Option, string Key)[] Ap =
    {
        (new("ap.enabled", "Archipelago", "Archipelago", OptionKind.Choice, OptionValue.From("off"),
            "On connects the game to an Archipelago multiworld room when it starts. Chests, drawers, pots, hidden spots and the Master Rod fishing spot then hold items for every player in the room, and the room sends you yours while you walk the field. Key items and the Dragon gear stay where the game put them. The randomizer and achievements are off while it is on; each room keeps its own saves in saves/ap.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "Enabled"),
        (new("ap.host", "Archipelago", "Server", OptionKind.Text, OptionValue.From("archipelago.gg"),
            "The room's server address, as the room page shows it (for example archipelago.gg). Secure (wss) is tried first."), "Host"),
        (new("ap.port", "Archipelago", "Port", OptionKind.Text, OptionValue.From("38281"),
            "The room's port: the number after the colon in the room's address."), "Port"),
        (new("ap.slot", "Archipelago", "Slot name", OptionKind.Text, OptionValue.From(""),
            "Your name in the room, exactly as in your player YAML (capital letters count; at most 16 characters)."), "Slot"),
        (new("ap.password", "Archipelago", "Password", OptionKind.Text, OptionValue.From(""),
            "Only when the room has one. It is stored " + (OperatingSystem.IsWindows() ? "encrypted for your Windows account" : HostPlatform.Mobile ? "in this app's private storage" : "in archipelago.ini, readable only by your account") + " and never shown again; clear the row to remove it."), "PasswordProtected"),
        (new("ap.deathlink", "Archipelago", "DeathLink", OptionKind.Choice, OptionValue.From("off"),
            "On: when your party falls in battle, everyone in the room with DeathLink falls too, and when one of them falls, your party falls in battle: at once if you are fighting, else in your next battle (back to the last dragon shrine, as any defeat). Your player YAML gets the same choice, and the room's choice wins when the game connects. Also in the in-game settings menu.",
            Choices: new[] { new ChoiceItem("off", "Off"), new ChoiceItem("on", "On") }), "DeathLink"),
    };

    /// <summary>The room password the game would send: PasswordProtected decrypted, else the plain Password key, else "".</summary>
    public static string StoredApPassword(string gameFolder)
    {
        var (document, _) = new NativeFileStore(Path.Combine(gameFolder, ArchipelagoFile)).ReadIni();
        if (document?.Get(ApSection, "PasswordProtected")?.Trim() is { Length: > 0 } sealedText) return Dpapi.Unprotect(sealedText);
        return document?.Get(ApSection, "Password")?.Trim() ?? "";
    }

    /// <summary>Port text as the game reads it: digits only, 1-65535, else the default.</summary>
    public static string PortText(string text) =>
        int.TryParse(text.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out var port) && port is > 0 and < 65536 ? port.ToString(CultureInfo.InvariantCulture) : "38281";

    private static string OneLine(string text, int max)
    {
        var kept = new string(text.Where(ch => ch >= ' ' && ch != (char)0x7F).ToArray()).Trim();
        return kept.Length > max ? kept[..max] : kept;
    }

    // ---------------------------------------------------------------- keys kept in lists and in keybinds.ini

    public const string KeybindsFile = "keybinds.ini";

    /// <summary>[KeyMap] Load/Save: one comma list each. The game has keys for slots 1 to 4 only; a list's further entries are kept as they are.</summary>
    private static readonly OptionDefinition[] LoadSlots = Enumerable.Range(1, 4).Select(n =>
        OptionDefinition.KeyBinding($"key.load{n}", "Save states", $"Load slot {n}", $"F{n}", $"Loads save-state slot {n}. Click, then press the key or key combination.", chords: true)).ToArray();
    private static readonly OptionDefinition[] SaveSlots = Enumerable.Range(1, 4).Select(n =>
        OptionDefinition.KeyBinding($"key.save{n}", "Save states", $"Save slot {n}", $"Shift+F{n}", $"Saves the moment into slot {n}. Click, then press the key or key combination.", chords: true)).ToArray();

    /// <summary>keybinds.ini [player1]: the SNES pad on the keyboard.</summary>
    private static readonly (string Key, string Label, string Fallback)[] PadKeys =
    {
        ("up", "Up", "Up"), ("down", "Down", "Down"), ("left", "Left", "Left"), ("right", "Right", "Right"),
        ("a", "A (confirm)", "X"), ("b", "B (cancel, hold to run)", "Z"), ("x", "X (menu)", "S"), ("y", "Y", "A"),
        ("l", "L", "C"), ("r", "R", "V"), ("start", "Start", "Return"), ("select", "Select", "Right Shift"),
    };
    private static readonly OptionDefinition[] PadKeyOptions = PadKeys.Select(k =>
        OptionDefinition.KeyBinding("pad." + k.Key, "Keyboard", k.Label, k.Fallback, "The key for the SNES " + k.Label.Split(' ')[0] + " button when you play on the keyboard. Click, then press a key.")).ToArray();

    /// <summary>
    /// config.ini [Controller] Action2Key / Action3Key: the keyboard keys of the game's "Party rotate" and "Party rotate
    /// back" actions (src/bof_defx.c), stored as SDL scancodes. The game gives a missing key its default (E, Q); 0 is no key.
    /// </summary>
    public static readonly (string Key, string Id, string Label, string Fallback)[] RotateKeys =
    {
        ("Action2Key", "rotate.key", "Party rotate", "E"), ("Action3Key", "rotate.key.back", "Party rotate back", "Q"),
    };
    private static readonly OptionDefinition[] RotateKeyOptions = RotateKeys.Select(k =>
        OptionDefinition.KeyBinding(k.Id, "Keyboard", k.Label, k.Fallback, (k.Id == "rotate.key"
            ? "With Party rotate set to the rotate buttons: on the field, this key sends the leader to the back of the front row."
            : "With Party rotate set to the rotate buttons: on the field, this key turns the party the other way.")
            + " It is the game's own button, never the SNES pad's. Click, then press a key.")).ToArray();

    /// <summary>SDL scancodes of the key names the launcher writes (SDL_scancode.h).</summary>
    private static readonly Dictionary<string, int> Scancodes = BuildScancodes();
    private static Dictionary<string, int> BuildScancodes()
    {
        var map = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        for (var c = 'A'; c <= 'Z'; c++) map[c.ToString()] = 4 + (c - 'A');
        for (var c = '1'; c <= '9'; c++) map[c.ToString()] = 30 + (c - '1');
        map["0"] = 39;
        string[] run = { "Return", "Escape", "Backspace", "Tab", "Space", "-", "=", "[", "]", "\\", "#", ";", "'", "`", ",", ".", "/", "CapsLock" };
        for (var i = 0; i < run.Length; i++) map[run[i]] = 40 + i;
        for (var i = 1; i <= 12; i++) map["F" + i] = 57 + i;
        string[] nav = { "PrintScreen", "ScrollLock", "Pause", "Insert", "Home", "PageUp", "Delete", "End", "PageDown", "Right", "Left", "Down", "Up", "Numlock",
            "Keypad /", "Keypad *", "Keypad -", "Keypad +", "Keypad Enter", "Keypad 1", "Keypad 2", "Keypad 3", "Keypad 4", "Keypad 5", "Keypad 6",
            "Keypad 7", "Keypad 8", "Keypad 9", "Keypad 0", "Keypad ." };
        for (var i = 0; i < nav.Length; i++) map[nav[i]] = 70 + i;
        map["Application"] = 101; map["Keypad ="] = 103; map["Menu"] = 118;
        for (var i = 13; i <= 24; i++) map["F" + i] = 104 + (i - 13);
        string[] mods = { "Left Ctrl", "Left Shift", "Left Alt", "Left GUI", "Right Ctrl", "Right Shift", "Right Alt", "Right GUI" };
        for (var i = 0; i < mods.Length; i++) map[mods[i]] = 224 + i;
        return map;
    }
    public static int ScancodeOf(string name) => Scancodes.TryGetValue(name, out var code) ? code : 0;
    public static string? KeyNameOf(int scancode) => scancode <= 0 ? KeyNames.None : Scancodes.FirstOrDefault(pair => pair.Value == scancode).Key;

    private static void ReadSlots(IniDocument? document, string key, OptionDefinition[] slots, Dictionary<string, JsonElement> values)
    {
        var list = document?.Get("KeyMap", key) is { } raw ? KeyNames.SplitList(StripInlineComment(raw)) : Array.Empty<string>();
        for (var i = 0; i < slots.Length; i++)
            values[slots[i].Id] = i < list.Count && KeyNames.Normalize(list[i], true) is { } k ? OptionValue.From(k) : slots[i].DefaultValue.Clone();
    }

    private static string SlotList(IniDocument document, string key, OptionDefinition[] slots, IReadOnlyDictionary<string, JsonElement> values)
    {
        var list = document.Get("KeyMap", key) is { } raw ? KeyNames.SplitList(StripInlineComment(raw)) : Array.Empty<string>();
        return KeyNames.JoinList(slots.Select(slot => values[slot.Id].GetString()!).Concat(list.Skip(slots.Length)));
    }

    /// <summary>The keys the save-state menu and rewind had before F7 and F8. The game moves them once in a file without
    /// KeyMapVersion 2, so the rows show the new keys already; a key saved here comes with that version, and stays.</summary>
    private static readonly (string Id, string[] Old)[] OldStateKeys = { ("key.statemenu", new[] { "F11" }), ("key.rewind", new[] { "Backspace", "F12" }) };
    private static bool KeysAreOld(IniDocument document) =>
        !(document.Get("KeyMap", "KeyMapVersion") is { } text && int.TryParse(StripInlineComment(text), out var version) && version >= 2);

    private static IEnumerable<OptionDefinition> KeyOptions => LoadSlots.Concat(SaveSlots).Concat(PadKeyOptions).Concat(RotateKeyOptions);

    public static IEnumerable<OptionDefinition> Options => Fields.Select(f => f.Option).Append(Language).Append(OriginalMusic).Append(TextSpeed).Append(Run).Append(BattleSides).Concat(Assists.Select(a => a.Option)).Append(GbaRom).Append(BattleUi).Append(Portraits).Append(Icons).Append(GbaColors).Concat(Rando.Select(r => r.Option)).Concat(Ap.Select(a => a.Option)).Concat(KeyOptions);

    public static (Dictionary<string, JsonElement> Values, string Revision) Read(string gameFolder)
    {
        var values = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        var (document, configRevision) = new NativeFileStore(Path.Combine(gameFolder, ConfigFile)).ReadIni();
        foreach (var field in Fields)
        {
            var text = document?.Get(field.Section, field.Key);
            values[field.Option.Id] = text is null ? field.Option.DefaultValue.Clone() : Parse(field.Option, StripInlineComment(text)) ?? field.Option.DefaultValue.Clone();
        }
        ReadSlots(document, "Load", LoadSlots, values);
        ReadSlots(document, "Save", SaveSlots, values);
        if (document is not null && KeysAreOld(document))
            foreach (var (id, old) in OldStateKeys)
            {
                var now = Fields.First(field => field.Option.Id == id).Option.DefaultValue;
                if (old.Contains(values[id].GetString(), StringComparer.OrdinalIgnoreCase)
                    && !Fields.Any(field => field.Section == "KeyMap" && field.Option.Id != id && values[field.Option.Id].GetString() == now.GetString())
                    && !LoadSlots.Concat(SaveSlots).Any(slot => values[slot.Id].GetString() == now.GetString()))
                    values[id] = now.Clone();
            }
        for (var i = 0; i < RotateKeys.Length; i++)
            values[RotateKeyOptions[i].Id] = document?.Get("Controller", RotateKeys[i].Key) is { } raw
                && int.TryParse(StripInlineComment(raw), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var code)
                && KeyNameOf(code) is { } name ? OptionValue.From(name) : RotateKeyOptions[i].DefaultValue.Clone();
        var (pad, padRevision) = new NativeFileStore(Path.Combine(gameFolder, KeybindsFile)).ReadIni();
        for (var i = 0; i < PadKeys.Length; i++)
            values[PadKeyOptions[i].Id] = pad?.Get("player1", PadKeys[i].Key) is { } raw && KeyNames.Normalize(StripInlineComment(raw), false) is { } k
                ? OptionValue.From(k) : PadKeyOptions[i].DefaultValue.Clone();
        configRevision += "+" + padRevision;
        var (language, languageRevision) = FirstWord(gameFolder, LanguageFile);
        // The game falls back to English for a code it does not know, so that is what is shown.
        values[LanguageId] = OptionValue.From(Language.Choices!.Any(choice => choice.Value == language) ? language! : Translations.English);
        var (music, musicRevision) = FirstWord(gameFolder, MusicFile);
        values[OriginalMusicId] = OptionValue.From(music is not null && music.StartsWith("original", StringComparison.Ordinal));
        var (speed, speedRevision) = FirstWord(gameFolder, TextSpeedFile);
        values[TextSpeedId] = OptionValue.From(TextSpeed.Choices!.Any(choice => choice.Value == speed) ? speed! : "original");
        var (run, runRevision) = FirstWord(gameFolder, RunFile);
        values[RunId] = OptionValue.From(Run.Choices!.Any(choice => choice.Value == run) ? run! : "off");
        var (sides, sidesRevision) = FirstWord(gameFolder, BattleSidesFile);
        values[BattleSidesId] = OptionValue.From(sides is "black" or "blur" ? sides : "art");
        var revision = configRevision + "+" + languageRevision + "+" + musicRevision + "+" + speedRevision + "+" + runRevision + "+" + sidesRevision;
        foreach (var assist in Assists)
        {
            var (word, wordRevision) = FirstWord(gameFolder, assist.File);
            values[assist.Option.Id] = OptionValue.From(assist.Option.Choices!.Any(choice => choice.Value == word) ? word! : assist.Option.DefaultValue.GetString()!);
            revision += "+" + wordRevision;
        }
        var (gbaRom, gbaRomRevision) = new NativeFileStore(Path.Combine(gameFolder, GbaRomFile)).Read();
        values[GbaRomId] = OptionValue.From(gbaRom is null ? "" : FirstLine(gbaRom));
        var (battleUi, battleUiRevision) = FirstWord(gameFolder, BattleUiFile);
        values[BattleUiId] = OptionValue.From(battleUi == "gba" ? "gba" : "snes");
        var (gbaColors, gbaColorsRevision) = FirstWord(gameFolder, GbaColorsFile);
        values[GbaColorsId] = OptionValue.From(gbaColors == "gba" ? "gba" : "corrected");
        var (portraits, portraitsRevision) = FirstWord(gameFolder, PortraitsFile);
        values[PortraitsId] = OptionValue.From(portraits == "gba" ? "gba" : "snes");
        var (icons, iconsRevision) = FirstWord(gameFolder, IconsFile);
        values[IconsId] = OptionValue.From(icons == "gba" ? "gba" : "snes");
        revision += "+" + gbaRomRevision + "+" + battleUiRevision + "+" + gbaColorsRevision + "+" + portraitsRevision + "+" + iconsRevision;
        var (pack, packRevision) = PackName(gameFolder, PalettePackFile);
        values[PalettePackId] = OptionValue.From(pack is not null && PaletteFiles(gameFolder).FirstOrDefault(name => name.Equals(pack, StringComparison.OrdinalIgnoreCase)) is { } known ? known : "off");
        revision += "+" + packRevision;
        var (textPack, textPackRevision) = PackName(gameFolder, TextPackFile);
        values[TextPackId] = OptionValue.From(textPack is not null && TextPackFiles(gameFolder).FirstOrDefault(name => name.Equals(textPack, StringComparison.OrdinalIgnoreCase)) is { } found ? found : "off");
        revision += "+" + textPackRevision;
        var (rando, randoRevision) = new NativeFileStore(Path.Combine(gameFolder, RandomizerFile)).ReadIni();
        foreach (var (option, key) in Rando)
        {
            var raw = rando?.Get(RandoSection, key)?.Trim();
            values[option.Id] = option.Kind == OptionKind.Text
                ? OptionValue.From(raw ?? "")
                : OptionValue.From(raw is not null && option.Choices!.FirstOrDefault(c => c.Value.Equals(raw, StringComparison.OrdinalIgnoreCase)) is { } c ? c.Value : option.DefaultValue.GetString()!);
        }
        revision += "+" + randoRevision;
        var (ap, apRevision) = new NativeFileStore(Path.Combine(gameFolder, ArchipelagoFile)).ReadIni();
        foreach (var (option, key) in Ap)
        {
            var raw = ap?.Get(ApSection, key)?.Trim();
            values[option.Id] = option.Id == "ap.password" ? OptionValue.From(string.IsNullOrEmpty(raw) ? "" : ApPasswordStored)
                : option.Kind == OptionKind.Text ? OptionValue.From(string.IsNullOrEmpty(raw) ? option.DefaultValue.GetString()! : raw)
                : OptionValue.From(raw is not null && option.Choices!.FirstOrDefault(c => c.Value.Equals(raw, StringComparison.OrdinalIgnoreCase)) is { } c ? c.Value : option.DefaultValue.GetString()!);
        }
        revision += "+" + apRevision;
        return (values, revision);
    }

    /// <summary>The file writes for the changed values. gameFolder is where the settings are; programFolder is where the game is, when that is another one. Throws when config.ini does not exist yet and one of its keys changed.</summary>
    public static IReadOnlyList<FileEdit> Plan(string gameFolder, IReadOnlyDictionary<string, JsonElement> before, IReadOnlyDictionary<string, JsonElement> after, string? programFolder = null)
    {
        bool Changed(string id) => after[id].GetRawText() != before[id].GetRawText();
        var edits = new List<FileEdit>();
        var changed = Fields.Where(field => Changed(field.Option.Id)).ToList();
        var loadChanged = LoadSlots.Any(slot => Changed(slot.Id));
        var saveChanged = SaveSlots.Any(slot => Changed(slot.Id));
        var rotateChanged = RotateKeyOptions.Any(option => Changed(option.Id));
        if (changed.Count > 0 || loadChanged || saveChanged || rotateChanged)
        {
            var store = new NativeFileStore(Path.Combine(gameFolder, ConfigFile));
            var (bytes, revision) = store.Read();
            // The game writes a complete config.ini the first time it runs. A partial file written first would
            // change which defaults it starts from, so wait for that.
            // The game writes a complete config.ini the first time it runs; a partial one written first would change
            // which defaults it starts from. Releases ship that same file as config.default.ini, so start from it.
            bytes ??= DefaultConfig(programFolder ?? gameFolder);
            if (bytes is null) throw new InvalidOperationException("Start the game once so it creates config.ini, then change Display, Audio or RetroAchievements here.");
            var document = IniDocument.FromBytes(bytes);
            foreach (var field in changed)
            {
                var value = after[field.Option.Id];
                var raw = document.Get(field.Section, field.Key);
                var old = raw is null ? null : StripInlineComment(raw);
                var comment = raw is not null && raw.IndexOfAny(new[] { '#', ';' }) is var cut && cut >= 0 ? " " + raw[cut..] : "";
                document.Set(field.Section, field.Key, field.Option.Kind switch
                {
                    OptionKind.Boolean => BoolText(value.GetBoolean(), old),
                    OptionKind.Integer => value.GetInt32().ToString(CultureInfo.InvariantCulture),
                    _ => value.GetString()!,
                } + comment);
            }
            if (loadChanged) document.Set("KeyMap", "Load", SlotList(document, "Load", LoadSlots, after));
            if (saveChanged) document.Set("KeyMap", "Save", SlotList(document, "Save", SaveSlots, after));
            if ((loadChanged || saveChanged || changed.Any(field => field.Section == "KeyMap")) && KeysAreOld(document))
            {
                foreach (var field in Fields.Where(field => OldStateKeys.Any(old => old.Id == field.Option.Id) && document.Get(field.Section, field.Key) is not null))
                    document.Set(field.Section, field.Key, after[field.Option.Id].GetString()!);
                document.Set("KeyMap", "KeyMapVersion", "2");
            }
            for (var i = 0; i < RotateKeys.Length; i++)
                if (Changed(RotateKeyOptions[i].Id))
                    document.Set("Controller", RotateKeys[i].Key, ScancodeOf(after[RotateKeyOptions[i].Id].GetString()!).ToString(CultureInfo.InvariantCulture));
            edits.Add(new(store.FilePath, bytes, revision, document.ToBytes()));
        }
        if (PadKeyOptions.Any(option => Changed(option.Id)))
        {
            var store = new NativeFileStore(Path.Combine(gameFolder, KeybindsFile));
            var (bytes, revision) = store.Read();
            // The game writes keybinds.ini (with its comments) on its first run; until then start from the same defaults.
            var document = bytes is null ? IniDocument.FromBytes(Encoding.UTF8.GetBytes("# SNES Controller Keybinds\n")) : IniDocument.FromBytes(bytes);
            for (var i = 0; i < PadKeys.Length; i++)
                if (bytes is null || Changed(PadKeyOptions[i].Id))
                    document.Set("player1", PadKeys[i].Key, after[PadKeyOptions[i].Id].GetString()!);
            edits.Add(new(store.FilePath, bytes, revision, document.ToBytes()));
        }
        if (Changed(LanguageId)) edits.Add(TextEdit(gameFolder, LanguageFile, after[LanguageId].GetString()!));
        if (Changed(OriginalMusicId)) edits.Add(TextEdit(gameFolder, MusicFile, after[OriginalMusicId].GetBoolean() ? "original" : "pack"));
        if (Changed(TextSpeedId)) edits.Add(TextEdit(gameFolder, TextSpeedFile, after[TextSpeedId].GetString()!));
        if (Changed(RunId)) edits.Add(TextEdit(gameFolder, RunFile, after[RunId].GetString()!));
        if (Changed(BattleSidesId)) edits.Add(TextEdit(gameFolder, BattleSidesFile, after[BattleSidesId].GetString()!));
        foreach (var assist in Assists)
            if (Changed(assist.Option.Id)) edits.Add(TextEdit(gameFolder, assist.File, after[assist.Option.Id].GetString()!));
        if (Changed(GbaRomId))
        {
            var store = new NativeFileStore(Path.Combine(gameFolder, GbaRomFile));
            var (bytes, revision) = store.Read();
            var path = FirstLine(Encoding.UTF8.GetBytes(after[GbaRomId].GetString() ?? ""));
            edits.Add(new(store.FilePath, bytes, revision, new UTF8Encoding(false).GetBytes(path.Length == 0 ? "" : path + "\n")));
        }
        if (Changed(BattleUiId)) edits.Add(TextEdit(gameFolder, BattleUiFile, after[BattleUiId].GetString()!));
        if (Changed(GbaColorsId)) edits.Add(TextEdit(gameFolder, GbaColorsFile, after[GbaColorsId].GetString()!));
        if (Changed(PortraitsId)) edits.Add(TextEdit(gameFolder, PortraitsFile, after[PortraitsId].GetString()!));
        if (Changed(IconsId)) edits.Add(TextEdit(gameFolder, IconsFile, after[IconsId].GetString()!));
        if (after.ContainsKey(PalettePackId) && before.ContainsKey(PalettePackId) && Changed(PalettePackId))
            edits.Add(TextEdit(gameFolder, PalettePackFile, after[PalettePackId].GetString()!));
        if (after.ContainsKey(TextPackId) && before.ContainsKey(TextPackId) && Changed(TextPackId))
            edits.Add(TextEdit(gameFolder, TextPackFile, after[TextPackId].GetString()!));
        if (Rando.Any(r => Changed(r.Option.Id)))
        {
            var store = new NativeFileStore(Path.Combine(gameFolder, RandomizerFile));
            var (bytes, revision) = store.Read();
            var document = IniDocument.FromBytes(bytes ?? Encoding.UTF8.GetBytes("# The randomizer's settings (Breath of Fire Companion writes this file)\n[" + RandoSection + "]\n"));
            foreach (var (option, key) in Rando)
                if (bytes is null || Changed(option.Id))
                    document.Set(RandoSection, key, SeedText(after[option.Id].GetString()!));
            edits.Add(new(store.FilePath, bytes, revision, document.ToBytes()));
        }
        if (Ap.Any(a => Changed(a.Option.Id)))
        {
            var store = new NativeFileStore(Path.Combine(gameFolder, ArchipelagoFile));
            var (bytes, revision) = store.Read();
            var document = IniDocument.FromBytes(bytes ?? Encoding.UTF8.GetBytes("# Archipelago settings (Breath of Fire Companion writes this file)\n[" + ApSection + "]\n"));
            foreach (var (option, key) in Ap)
            {
                if (bytes is not null && !Changed(option.Id)) continue;
                var text = after[option.Id].GetString()!;
                if (option.Id == "ap.password")
                {
                    if (text == ApPasswordStored) continue;   /* unchanged: keep what is stored */
                    document.Set(ApSection, key, text.Length == 0 ? "" : Dpapi.Protect(OneLine(text, 127)));
                    continue;
                }
                document.Set(ApSection, key, option.Id switch
                {
                    "ap.port" => PortText(text),
                    "ap.host" => OneLine(text, 255),
                    "ap.slot" => OneLine(text, 63),
                    _ => text,
                });
            }
            edits.Add(new(store.FilePath, bytes, revision, document.ToBytes()));
        }
        return edits;
    }

    /// <summary>A seed as the game reads it: one line of printable ASCII, at most 64 characters, trimmed.</summary>
    public static string SeedText(string text)
    {
        var kept = new string(text.Where(ch => ch >= ' ' && ch < (char)0x7F).ToArray()).Trim();
        return kept.Length > 64 ? kept[..64].TrimEnd() : kept;
    }

    /// <summary>The game's own first-run config.ini, shipped beside it as config.default.ini; null when absent.</summary>
    public static byte[]? DefaultConfig(string gameFolder)
    {
        var path = Path.Combine(gameFolder, "config.default.ini");
        return File.Exists(path) ? File.ReadAllBytes(path) : null;
    }

    /// <summary>The one-word option files beside the game.</summary>
    public static IEnumerable<string> WordFiles => new[] { LanguageFile, MusicFile, TextSpeedFile, RunFile, BattleSidesFile, PalettePackFile, TextPackFile }.Concat(Assists.Select(a => a.File));

    private static FileEdit TextEdit(string gameFolder, string file, string word)
    {
        var store = new NativeFileStore(Path.Combine(gameFolder, file));
        var (bytes, revision) = store.Read();
        return new(store.FilePath, bytes, revision, new UTF8Encoding(false).GetBytes(word + "\n"));
    }

    /// <summary>The first line of a UTF-8 file, trimmed of spaces and quotes (a path).</summary>
    private static string FirstLine(byte[] bytes) =>
        new UTF8Encoding(false).GetString(bytes).TrimStart('\uFEFF').Split('\n')[0].Trim().Trim('"').Trim();

    /// <summary>The first word of a one-word file the game reads, or null when there is none.</summary>
    private static (string? Word, string Revision) FirstWord(string gameFolder, string file)
    {
        var (bytes, revision) = new NativeFileStore(Path.Combine(gameFolder, file)).Read();
        if (bytes is null) return (null, revision);
        var word = Encoding.UTF8.GetString(bytes).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
        return (word, revision);
    }

    /// <summary>The pack named in a file the game reads as a whole line: a file name, so it can hold spaces.</summary>
    private static (string? Name, string Revision) PackName(string gameFolder, string file)
    {
        var (bytes, revision) = new NativeFileStore(Path.Combine(gameFolder, file)).Read();
        return (bytes is null ? null : FirstLine(bytes), revision);
    }

    private static JsonElement? Parse(OptionDefinition option, string text)
    {
        switch (option.Kind)
        {
            case OptionKind.Boolean:
                return ParseBool(text) is { } flag ? OptionValue.From(flag) : null;
            case OptionKind.Integer:
                if (!int.TryParse(text, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var number)) return null;
                if (option.Id is "audio.volume" or "video.color_filter_strength") number = Math.Clamp(number, 0, 100);   // the game clamps it too
                var value = OptionValue.From(number);
                return OptionValidation.ValidateValue(option, value) is null ? value : null;
            case OptionKind.Key:
                return KeyNames.Normalize(text, option.KeyChords) is { } key ? OptionValue.From(key) : null;
            default:
                var choice = option.Id switch
                {
                    "video.vsync" => text.Equals("adaptive", StringComparison.OrdinalIgnoreCase) || text == "2" ? "adaptive" : ParseBool(text) is { } on ? (on ? "1" : "0") : null,
                    "video.color_filter" => text.ToLowerInvariant() switch
                    {
                        "" or "none" or "off" => "none",
                        "protan" or "protanopia" => "protanopia", "deutan" or "deuteranopia" => "deuteranopia", "tritan" or "tritanopia" => "tritanopia",
                        "protan-sim" or "protanopia-sim" => "protanopia-sim", "deutan-sim" or "deuteranopia-sim" => "deuteranopia-sim",
                        "tritan-sim" or "tritanopia-sim" => "tritanopia-sim",
                        _ => null,
                    },
                    "video.aspect" => text.ToLowerInvariant() switch { "4:3" or "crt" or "0" => "4:3", "8:7" or "squarepixels" or "1" => "8:7", "1:1" or "squareframe" or "2" => "1:1", _ => null },
                    _ => option.Choices!.FirstOrDefault(item => item.Value == text)?.Value,
                };
                return choice is null ? null : OptionValue.From(choice);
        }
    }

    /// <summary>The runner's ParseBool: 0/1, true/false, yes/no, on/off, any case.</summary>
    private static bool? ParseBool(string text) => text.ToLowerInvariant() switch
    {
        "1" or "true" or "yes" or "on" => true,
        "0" or "false" or "no" or "off" => false,
        _ => null,
    };

    /// <summary>Writes a Boolean the way the file already spells it (true/false or 1/0).</summary>
    private static string BoolText(bool value, string? old) =>
        old is not null && (old.Equals("true", StringComparison.OrdinalIgnoreCase) || old.Equals("false", StringComparison.OrdinalIgnoreCase))
            ? (value ? "true" : "false") : (value ? "1" : "0");

    private static string StripInlineComment(string value)
    {
        var cut = value.IndexOfAny(new[] { '#', ';' });
        return (cut < 0 ? value : value[..cut]).Trim();
    }
}

/// <summary>The voices installed on this computer, plus Default: the SAPI "Desktop" voices and the OneCore voices
/// added in Windows Settings > Time &amp; language > Speech (issue #6). The game lists the same two registry keys
/// (src/bof_tts.c). The value is the token's name (the last part of its registry path), as tts_voice.txt has always
/// held it; a name in both keys is listed once.</summary>
public static class Voices
{
    public static readonly string[] Keys =
    {
        @"SOFTWARE\Microsoft\Speech\Voices\Tokens",
        @"SOFTWARE\Microsoft\Speech_OneCore\Voices\Tokens",
    };

    public static ChoiceItem[] Choices()
    {
        var list = new List<ChoiceItem> { new("default", "Default") };
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
#if WINDOWS
        foreach (var path in Keys)
        {
            try
            {
                using var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(path);
                foreach (var name in key?.GetSubKeyNames() ?? Array.Empty<string>())
                {
                    if (!seen.Add(name)) continue;
                    using var token = key!.OpenSubKey(name);
                    using var attrs = token?.OpenSubKey("Attributes");
                    list.Add(new(name, Label(name, token?.GetValue("") as string, attrs?.GetValue("Name") as string)));
                }
            }
            catch (Exception) { /* no registry access: this key's voices are left out */ }
        }
#endif
        return list.ToArray();
    }

    /// <summary>"Microsoft Maria - Portuguese (Brazil)" (the token's description) and "Microsoft Maria" (its Name
    /// attribute) -> "Microsoft Maria (Portuguese, Brazil)".</summary>
    public static string Label(string tokenName, string? description, string? attributeName)
    {
        var desc = description ?? "";
        var cut = desc.IndexOf(" - ", StringComparison.Ordinal);
        var name = !string.IsNullOrWhiteSpace(attributeName) ? attributeName : cut > 0 ? desc[..cut] : desc.Length > 0 ? desc : tokenName;
        if (cut < 0) return name;
        var language = desc[(cut + 3)..].Replace(" (", ", ").Replace("(", "").Replace(")", "").Trim();
        return language.Length > 0 ? $"{name} ({language})" : name;
    }
}
