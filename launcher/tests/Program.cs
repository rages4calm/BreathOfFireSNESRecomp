using System.Diagnostics;
using System.Text;
using System.Text.Json;
using Companion.Launcher.Core;
using Companion.Launcher.Input;
using Companion.Launcher.Languages;
using Companion.Launcher.Music;

// Adapter checks on a temporary game folder with synthetic files only. The ROM, the translation patches and the built
// game are read from where they are (BOF_ROM, BOF_LANGUAGES, BOF_EXE) when given; checks that need them say so when skipped.
var checks = 0;
var skipped = new List<string>();
void Check(bool condition, string name) { if (!condition) throw new Exception("FAIL: " + name); checks++; }

var root = Path.Combine(Path.GetTempPath(), "bof-companion-tests-" + Guid.NewGuid().ToString("N"));
var game = Path.Combine(root, "game");
Directory.CreateDirectory(game);
try
{
    var rom = Environment.GetEnvironmentVariable("BOF_ROM");
    var patches = Environment.GetEnvironmentVariable("BOF_LANGUAGES");
    var exe = Environment.GetEnvironmentVariable("BOF_EXE");
    var haveRom = rom is not null && RomCheck.Check(rom).Kind == RomCheck.Kind.Usa;
    if (!haveRom) skipped.Add("ROM checks (set BOF_ROM to the USA ROM)");

    File.WriteAllBytes(Path.Combine(game, GameProcess.ExeName), Array.Empty<byte>());   // a stand-in: only its name is checked
    File.WriteAllText(Path.Combine(game, "config.ini"),
        "[General]\nAutosave = 0\n\n[Graphics]\n# Window scale\nWindowScale = 3\nFullscreen = 0\n\n[Sound]\nEnableAudio = 1\nVolume = 100\n\n[GamepadMap]\nControls =   DpadUp, DpadDown, DpadLeft, DpadRight, Back, Start, B, A, Y, X, Lb, Rb\n");
    if (haveRom) File.WriteAllText(Path.Combine(game, "rom.cfg"), rom + "\n");

    // Palette packs are listed from the game folder's packs/ when the adapter is built; palettes-*.txt is the game's own listing.
    Directory.CreateDirectory(Path.Combine(game, "packs"));
    File.WriteAllText(Path.Combine(game, "packs", "green_ryu.txt"), "slot 8 D10D6741 - - - - 1AE0 1240 0DA0 - 5C1C 4C10 3008 - - - - -\n");
    Directory.CreateDirectory(Path.Combine(game, "languages")); File.WriteAllText(Path.Combine(game, "languages", "zh-CN.tsv"), ""); File.WriteAllText(Path.Combine(game, "languages", "简体中文 v2.tsv"), "");
    File.WriteAllText(Path.Combine(game, "packs", "palettes-4097.txt"), "#slot 0 00000000\n");
    var adapter = new GameAdapter(Path.Combine(root, "data"), game);
    var profile = GameAdapter.Original;

    // ---- settings: defaults read from the game's files; only changed keys are written
    var snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values[NativeConfig.LanguageId].GetString() == "en" && !snapshot.Values[NativeConfig.OriginalMusicId].GetBoolean(), "English and the pack by default");
    Check(snapshot.Values[NativeConfig.RetroAchievementsId].GetBoolean(), "RetroAchievements on by default, as the game");
    Check(snapshot.Values["video.scale"].GetInt32() == 3, "window size read from config.ini");
    var values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    Check(snapshot.Values["stats.enabled"].GetString() == "on" && snapshot.Values["speedrun.timer"].GetString() == "off" && snapshot.Values["access.tts"].GetString() == "off"
        && snapshot.Values["access.tts_rate"].GetString() == "normal" && snapshot.Values["access.tts_voice"].GetString() == "default", "stats on, timer and speech off by default");
    // Voices (issue #6): the OneCore voices added in Windows Settings are listed beside the SAPI ones, once each, by token name.
    Check(Voices.Label("MSTTS_V110_ptBR_MariaM", "Microsoft Maria - Portuguese (Brazil)", "Microsoft Maria") == "Microsoft Maria (Portuguese, Brazil)"
        && Voices.Label("TTS_MS_EN-US_ZIRA_11.0", "Microsoft Zira Desktop - English (United States)", null) == "Microsoft Zira Desktop (English, United States)"
        && Voices.Label("X", null, null) == "X", "voice labels: name and language");
    {
        var voices = Voices.Choices();
        Check(voices[0].Value == "default" && voices.Select(c => c.Value.ToUpperInvariant()).Distinct().Count() == voices.Length, "voices: Default first, no duplicates");
        using var onecore = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(Voices.Keys[1]);
        Check((onecore?.GetSubKeyNames() ?? Array.Empty<string>()).All(n => voices.Any(c => string.Equals(c.Value, n, StringComparison.OrdinalIgnoreCase))),
            "voices: every OneCore voice is listed");
    }
    Check(snapshot.Values["input.mouse"].GetString() == "off" && snapshot.Values["input.mouse_pointer"].GetString() == "auto", "mouse off, pointer auto-hide by default");
    Check(snapshot.Values["video.smooth_motion"].GetString() == "off", "smooth motion off by default");
    Check(snapshot.Values["menu.compare"].GetString() == "on" && snapshot.Values["menu.exp_next"].GetString() == "on" && snapshot.Values["menu.spell"].GetString() == "off"
        && snapshot.Values["menu.owned"].GetString() == "off" && snapshot.Values["battle.enemy_hp"].GetString() == "off" && snapshot.Values["speedrun.timer_corner"].GetString() == "top-right"
        && snapshot.Values["access.tts_captions"].GetString() == "off", "menu notes: compare and EXP on, the rest off; enemy HP and captions off; timer top right");
    Check(snapshot.Values["access.wave"].GetString() == "on", "screen wave effects on by default, as the game");
    Check(snapshot.Values["access.flash"].GetString() == "off", "reduce flashing off by default, as the game");
    values["menu.compare"] = OptionValue.From("off");
    values["menu.spell"] = OptionValue.From("on");
    values["battle.enemy_hp"] = OptionValue.From("numbers");
    values["speedrun.timer_corner"] = OptionValue.From("bottom-left");
    values["access.tts_captions"] = OptionValue.From("on");
    values["access.wave"] = OptionValue.From("off");
    values["access.flash"] = OptionValue.From("on");
    values["video.scale"] = OptionValue.From(4);
    values[NativeConfig.LanguageId] = OptionValue.From("fr");
    values["access.tts"] = OptionValue.From("on");
    values["input.mouse"] = OptionValue.From("on");
    values["input.mouse_pointer"] = OptionValue.From("shown");
    values["video.smooth_motion"] = OptionValue.From("on");
    values["speedrun.timer"] = OptionValue.From("both");
    values[NativeConfig.OriginalMusicId] = OptionValue.From(true);
    if (!haveRom) values[GameAdapter.RomId] = OptionValue.From(Path.Combine(root, "missing.sfc"));
    adapter.ApplySettings(profile, values, snapshot.Revision);
    var ini = File.ReadAllText(Path.Combine(game, "config.ini"));
    Check(ini.Contains("WindowScale = 4") && ini.Contains("# Window scale") && ini.Contains("Controls =   DpadUp"), "config.ini: one key changed, comments and pad map kept");
    Check(File.ReadAllText(Path.Combine(game, "language.txt")).Trim() == "fr", "language.txt written");
    Check(File.ReadAllText(Path.Combine(game, "music.txt")).Trim() == "original", "music.txt written");
    Check(File.ReadAllText(Path.Combine(game, "tts.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "timer.txt")).Trim() == "both", "tts.txt and timer.txt written");
    Check(File.ReadAllText(Path.Combine(game, "mouse.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "mouse_pointer.txt")).Trim() == "shown", "mouse.txt and mouse_pointer.txt written");
    Check(File.ReadAllText(Path.Combine(game, "smooth_motion.txt")).Trim() == "on", "smooth_motion.txt written");
    Check(File.ReadAllText(Path.Combine(game, "menu_compare.txt")).Trim() == "off" && File.ReadAllText(Path.Combine(game, "menu_spell.txt")).Trim() == "on"
        && File.ReadAllText(Path.Combine(game, "enemy_hp.txt")).Trim() == "numbers" && File.ReadAllText(Path.Combine(game, "timer_corner.txt")).Trim() == "bottom-left"
        && File.ReadAllText(Path.Combine(game, "tts_captions.txt")).Trim() == "on", "menu, enemy HP, timer corner and caption files written");
    Check(File.ReadAllText(Path.Combine(game, "wave.txt")).Trim() == "off", "wave.txt written");
    Check(File.ReadAllText(Path.Combine(game, "flash.txt")).Trim() == "on", "flash.txt written");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["menu.spell"].GetString() == "on" && snapshot.Values["battle.enemy_hp"].GetString() == "numbers", "menu and enemy HP read back");
    Check(snapshot.Values[NativeConfig.LanguageId].GetString() == "fr" && snapshot.Values[NativeConfig.OriginalMusicId].GetBoolean(), "both read back");
    Check(snapshot.Values["video.smooth_motion"].GetString() == "on", "smooth motion read back");
    Check(snapshot.Values["access.wave"].GetString() == "off", "screen wave effects read back");
    Check(snapshot.Values["access.flash"].GetString() == "on", "reduce flashing read back");

    // ---- the GBA battle UI: Battle UI = GBA only with a verified USA GBA ROM; a wrong file is refused with its game code
    Check(snapshot.Values[NativeConfig.BattleUiId].GetString() == "snes" && snapshot.Values[NativeConfig.GbaRomId].GetString() == "", "battle UI SNES, no GBA ROM by default");
    Check(snapshot.Values[NativeConfig.GbaColorsId].GetString() == "corrected", "GBA colours Corrected by default");
    Check(snapshot.Values[NativeConfig.BattleSidesId].GetString() == "art", "battle sides Art by default");
    foreach (var (word, read) in new[] { ("blur", "blur"), ("black", "black"), ("art", "art") })
    {
        File.WriteAllText(Path.Combine(game, NativeConfig.BattleSidesFile), word + "\n");
        Check(adapter.ReadSettings(profile).Values[NativeConfig.BattleSidesId].GetString() == read, $"battle sides {word} read back");
    }
    File.Delete(Path.Combine(game, NativeConfig.BattleSidesFile));
    Check(snapshot.Values["video.stretch"].GetString() == "off", "stretch off by default");
    File.WriteAllText(Path.Combine(game, "stretch.txt"), "on\n");
    Check(adapter.ReadSettings(profile).Values["video.stretch"].GetString() == "on", "stretch read back");
    File.Delete(Path.Combine(game, "stretch.txt"));
    File.WriteAllText(Path.Combine(game, "exp.txt"), "3\n"); File.WriteAllText(Path.Combine(game, "gold.txt"), "3\n"); File.WriteAllText(Path.Combine(game, "drop_rate.txt"), "8\n");
    { var v = adapter.ReadSettings(profile).Values; Check(v["battle.exp"].GetString() == "3" && v["battle.gold"].GetString() == "3" && v["battle.drops"].GetString() == "8", "3x EXP and gold and 8x drops read back"); }
    Check(adapter.ReadSettings(profile).Values["battle.boss_exp"].GetString() == "same", "boss EXP follows EXP until it is set");
    File.WriteAllText(Path.Combine(game, "boss_exp.txt"), "1\n"); Check(adapter.ReadSettings(profile).Values["battle.boss_exp"].GetString() == "1", "boss EXP read back"); File.Delete(Path.Combine(game, "boss_exp.txt"));
    File.WriteAllText(Path.Combine(game, "exp.txt"), "max\n"); File.WriteAllText(Path.Combine(game, "god_mode.txt"), "on\n"); File.WriteAllText(Path.Combine(game, "max_stats.txt"), "on\n");
    { var v = adapter.ReadSettings(profile).Values; Check(v["battle.exp"].GetString() == "max" && v["battle.god_mode"].GetString() == "on" && v["battle.max_stats"].GetString() == "on", "maximum EXP, god mode and max stats read"); }
    File.Delete(Path.Combine(game, "god_mode.txt")); File.Delete(Path.Combine(game, "max_stats.txt"));
    File.Delete(Path.Combine(game, "exp.txt")); File.Delete(Path.Combine(game, "gold.txt")); File.Delete(Path.Combine(game, "drop_rate.txt"));
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values[NativeConfig.PortraitsId].GetString() == "snes", "Portraits SNES by default");
    Check(snapshot.Values[NativeConfig.IconsId].GetString() == "snes", "Icons SNES by default");
    {
        var sc = adapter.ReadSettings(profile);
        var vc = sc.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
        vc[NativeConfig.GbaColorsId] = OptionValue.From("gba");
        adapter.ApplySettings(profile, vc, sc.Revision);
        Check(File.ReadAllText(Path.Combine(game, NativeConfig.GbaColorsFile)).Trim() == "gba" && adapter.ReadSettings(profile).Values[NativeConfig.GbaColorsId].GetString() == "gba",
            "GBA colours = As on the GBA saved and read back (no GBA ROM needed)");
        File.Delete(Path.Combine(game, NativeConfig.GbaColorsFile));
        snapshot = adapter.ReadSettings(profile);
    }
    {
        bool Refused(string id, JsonElement value, string expect)
        {
            var s0 = adapter.ReadSettings(profile);
            var v = s0.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            v[id] = value;
            try { adapter.ApplySettings(profile, v, s0.Revision); return false; }
            catch (SettingsValidationException error) { return string.Join(" ", error.Errors).Contains(expect, StringComparison.Ordinal); }
        }
        Check(Refused(NativeConfig.BattleUiId, OptionValue.From("gba"), "needs your own Breath of Fire (USA) GBA ROM") && !File.Exists(Path.Combine(game, NativeConfig.BattleUiFile)),
            "Battle UI = GBA refused without a GBA ROM");
        Check(Refused(NativeConfig.PortraitsId, OptionValue.From("gba"), "Portraits: GBA needs your own Breath of Fire (USA) GBA ROM") && !File.Exists(Path.Combine(game, NativeConfig.PortraitsFile)),
            "Portraits = GBA refused without a GBA ROM");
        Check(Refused(NativeConfig.IconsId, OptionValue.From("gba"), "Icons: GBA needs your own Breath of Fire (USA) GBA ROM") && !File.Exists(Path.Combine(game, NativeConfig.IconsFile)),
            "Icons = GBA refused without a GBA ROM");
        var fake = new byte[GbaRomCheck.Size];
        System.Text.Encoding.ASCII.GetBytes("ABFE").CopyTo(fake, 0xAC);
        var fakePath = Path.Combine(root, "fake.gba");
        File.WriteAllBytes(fakePath, fake);
        Check(GbaRomCheck.Check(fakePath).Kind == GbaRomCheck.Kind.Other && Refused(NativeConfig.GbaRomId, OptionValue.From(fakePath), "contents differ"),
            "a GBA ROM with the right code but other contents is refused");
        System.Text.Encoding.ASCII.GetBytes("ABFP").CopyTo(fake, 0xAC);
        Check(GbaRomCheck.Identify(fake).Message.Contains("game code is ABFP", StringComparison.Ordinal) && GbaRomCheck.Identify(new byte[100]).Kind == GbaRomCheck.Kind.Other,
            "the European ROM and a short file are named in the refusal");
        Check(!File.Exists(Path.Combine(game, NativeConfig.GbaRomFile)), "nothing written for refused GBA settings");
        var gba = Environment.GetEnvironmentVariable("BOF_GBA_ROM");
        if (gba is not null && GbaRomCheck.Check(gba).Kind == GbaRomCheck.Kind.Usa)
        {
            var s1 = adapter.ReadSettings(profile);
            var v1 = s1.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            v1[NativeConfig.GbaRomId] = OptionValue.From(gba);
            adapter.ApplySettings(profile, v1, s1.Revision);
            Check(File.ReadAllText(Path.Combine(game, NativeConfig.GbaRomFile)).Trim() == gba, "gba_rom.txt holds the verified path");
            var s2 = adapter.ReadSettings(profile);
            var v2 = s2.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            v2[NativeConfig.BattleUiId] = OptionValue.From("gba");
            adapter.ApplySettings(profile, v2, s2.Revision);
            Check(File.ReadAllText(Path.Combine(game, NativeConfig.BattleUiFile)).Trim() == "gba" && adapter.ReadSettings(profile).Values[NativeConfig.BattleUiId].GetString() == "gba",
                "Battle UI = GBA saved once the GBA ROM is verified");
            var s4 = adapter.ReadSettings(profile);
            var v4 = s4.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            v4[NativeConfig.PortraitsId] = OptionValue.From("gba");
            v4[NativeConfig.IconsId] = OptionValue.From("gba");
            adapter.ApplySettings(profile, v4, s4.Revision);
            Check(File.ReadAllText(Path.Combine(game, NativeConfig.PortraitsFile)).Trim() == "gba" && adapter.ReadSettings(profile).Values[NativeConfig.PortraitsId].GetString() == "gba",
                "Portraits = GBA saved once the GBA ROM is verified");
            Check(File.ReadAllText(Path.Combine(game, NativeConfig.IconsFile)).Trim() == "gba" && adapter.ReadSettings(profile).Values[NativeConfig.IconsId].GetString() == "gba",
                "Icons = GBA saved once the GBA ROM is verified");
            // A GBA ROM that later goes missing never blocks other settings; the game falls back to the SNES look.
            File.WriteAllText(Path.Combine(game, NativeConfig.GbaRomFile), fakePath + "\n");
            var s3 = adapter.ReadSettings(profile);
            var v3 = s3.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            v3["video.smooth_motion"] = OptionValue.From("off");
            adapter.ApplySettings(profile, v3, s3.Revision);
            Check(File.ReadAllText(Path.Combine(game, "smooth_motion.txt")).Trim() == "off", "a bad GBA ROM does not block other settings");
            values["video.smooth_motion"] = OptionValue.From("off");
            File.Delete(Path.Combine(game, NativeConfig.GbaRomFile));
            File.Delete(Path.Combine(game, NativeConfig.BattleUiFile));
            File.Delete(Path.Combine(game, NativeConfig.PortraitsFile));
            File.Delete(Path.Combine(game, NativeConfig.IconsFile));
            snapshot = adapter.ReadSettings(profile);
        }
        else skipped.Add("GBA ROM checks (set BOF_GBA_ROM to the USA GBA ROM)");
    }

    // ---- palette pack (palette_pack.txt)
    var packOption = adapter.Definition.Options.Single(o => o.Id == NativeConfig.PalettePackId);
    Check(packOption.Choices!.Select(c => c.Value).SequenceEqual(new[] { "off", "green_ryu" }), "palette packs listed from packs/, without palettes-*.txt");
    Check(snapshot.Values[NativeConfig.PalettePackId].GetString() == "off", "no palette pack by default");
    Check(!snapshot.Values.ContainsKey("video.preview_split"), "no before/after split row (the in-game menu previews display rows itself)");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values[NativeConfig.PalettePackId] = OptionValue.From("green_ryu");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(File.ReadAllText(Path.Combine(game, "palette_pack.txt")).Trim() == "green_ryu" && !File.Exists(Path.Combine(game, "preview_split.txt")), "palette_pack.txt written, no preview_split.txt");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values[NativeConfig.PalettePackId].GetString() == "green_ryu", "pack read back");
    File.WriteAllText(Path.Combine(game, "palette_pack.txt"), "gone\n");
    Check(adapter.ReadSettings(profile).Values[NativeConfig.PalettePackId].GetString() == "off", "a pack that is not in packs/ shows Off, as the game plays");
    snapshot = adapter.ReadSettings(profile);

    // ---- text pack, a trial (text_pack.txt, languages/<name>.tsv)
    {
        var packs = Path.Combine(game, "languages");
        var row = adapter.Definition.Options.Single(o => o.Id == NativeConfig.TextPackId);
        Check(row.Choices!.Select(c => c.Value).SequenceEqual(new[] { "off", "zh-CN", "简体中文 v2" }), "text packs listed from languages/");
        snapshot = adapter.ReadSettings(profile);
        Check(snapshot.Values[NativeConfig.TextPackId].GetString() == "off", "no text pack by default");
        values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
        values[NativeConfig.TextPackId] = OptionValue.From("zh-CN");
        adapter.ApplySettings(profile, values, snapshot.Revision);
        Check(File.ReadAllText(Path.Combine(game, "text_pack.txt")).Trim() == "zh-CN" && adapter.ReadSettings(profile).Values[NativeConfig.TextPackId].GetString() == "zh-CN", "text_pack.txt written and read back");
        snapshot = adapter.ReadSettings(profile);
        values[NativeConfig.TextPackId] = OptionValue.From("简体中文 v2");
        adapter.ApplySettings(profile, values, snapshot.Revision);
        Check(File.ReadAllText(Path.Combine(game, "text_pack.txt")).Trim() == "简体中文 v2" && adapter.ReadSettings(profile).Values[NativeConfig.TextPackId].GetString() == "简体中文 v2", "a pack name with a space and other letters is written and read back");
        File.Delete(Path.Combine(packs, "zh-CN.tsv")); File.Delete(Path.Combine(packs, "简体中文 v2.tsv"));
        Check(adapter.ReadSettings(profile).Values[NativeConfig.TextPackId].GetString() == "off", "a text pack that is gone shows Off, as the game plays");
        File.Delete(Path.Combine(game, "text_pack.txt"));
        snapshot = adapter.ReadSettings(profile);
    }

    // ---- colour filter, fast-forward speed (config.ini) and fast-forward music (ff_music.txt)
    Check(snapshot.Values["video.color_filter"].GetString() == "none" && snapshot.Values["video.color_filter_strength"].GetInt32() == 70
        && snapshot.Values["game.turbo_speed"].GetString() == "0" && snapshot.Values["game.ff_music"].GetString() == "normal", "colour filter off, fast-forward max at normal tempo by default");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["video.color_filter"] = OptionValue.From("deuteranopia-sim");
    values["video.color_filter_strength"] = OptionValue.From(40);
    values["game.turbo_speed"] = OptionValue.From("4");
    values["game.ff_music"] = OptionValue.From("mute");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    ini = File.ReadAllText(Path.Combine(game, "config.ini"));
    Check(ini.Contains("ColorFilter=deuteranopia-sim") && ini.Contains("ColorFilterStrength=40") && ini.Contains("TurboSpeed=4"), "config.ini: colour filter and fast-forward speed written");
    Check(File.ReadAllText(Path.Combine(game, "ff_music.txt")).Trim() == "mute", "ff_music.txt written");
    File.WriteAllText(Path.Combine(game, "config.ini"), ini.Replace("ColorFilter=deuteranopia-sim", "ColorFilter = tritan"));
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["video.color_filter"].GetString() == "tritanopia" && snapshot.Values["game.turbo_speed"].GetString() == "4"
        && snapshot.Values["game.ff_music"].GetString() == "mute", "short filter names read as the game reads them; speed and music read back");
    File.WriteAllText(Path.Combine(game, "language.txt"), "de\n");
    Check(adapter.ReadSettings(profile).Values[NativeConfig.LanguageId].GetString() == "en", "an unknown code shows English, as the game plays");

    // ---- started by an AppImage: its variables stay out of the game, and the saves left beside it come along
    {
        string beside = Path.Combine(root, "downloads"), own = Path.Combine(root, "from appimage"), image = Path.Combine(beside, "BreathOfFire.AppImage");
        int Leave() { Environment.SetEnvironmentVariable("APPIMAGE", image); return AppImageHome.Leave(own); }
        Directory.CreateDirectory(Path.Combine(beside, "saves")); Directory.CreateDirectory(own);
        var sram = new byte[8192];
        File.WriteAllBytes(Path.Combine(beside, "saves", "save.srm"), sram);
        Check(Leave() == 0 && !Directory.Exists(Path.Combine(own, "saves")), "another game's saves are not taken");
        "CAPCOM!!"u8.CopyTo(sram.AsSpan(2));
        File.WriteAllBytes(Path.Combine(beside, "saves", "save.srm"), sram);
        File.WriteAllText(Path.Combine(beside, "saves", "save1.sav"), "state");
        Check(Leave() == 2 && File.ReadAllBytes(Path.Combine(own, "saves", "save.srm")).SequenceEqual(sram), "the saves beside the AppImage come along");
        Check(File.Exists(Path.Combine(beside, "saves", "save.srm")) && File.Exists(Path.Combine(beside, "saves", "save1.sav")), "and stay there as well");
        using (var child = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd", "/c echo [%APPIMAGE%]") { RedirectStandardOutput = true, UseShellExecute = false, CreateNoWindow = true })!)
            Check(child.StandardOutput.ReadToEnd().Trim() == "[%APPIMAGE%]", "a program started from here sees no APPIMAGE");
        File.WriteAllText(Path.Combine(own, "saves", "save.srm"), "newer");
        File.Delete(Path.Combine(own, "saves", "save1.sav"));
        Check(Leave() == 0 && File.ReadAllText(Path.Combine(own, "saves", "save.srm")) == "newer", "saves made since are never replaced");
        Check(AppImageHome.Leave(own) == 0, "without an AppImage nothing happens");
    }

    // ---- randomizer: randomizer.ini [Randomizer], free-text seed, presets; other lines kept
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["rando.enabled"].GetString() == "off" && snapshot.Values["rando.seed"].GetString() == "" && snapshot.Values["rando.preset"].GetString() == "standard", "randomizer off by default");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["rando.enabled"] = OptionValue.From("on");
    values["rando.seed"] = OptionValue.From("  Race night #3\t ");
    values["rando.preset"] = OptionValue.From("custom");
    values["rando.fishing"] = OptionValue.From("on");
    values["rando.shops"] = OptionValue.From("on");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    var randoIni = File.ReadAllText(Path.Combine(game, NativeConfig.RandomizerFile));
    Check(randoIni.Contains("[Randomizer]") && randoIni.Contains("Race night #3") && !randoIni.Contains("\t"), "randomizer.ini written with the seed as the game reads it");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["rando.enabled"].GetString() == "on" && snapshot.Values["rando.seed"].GetString() == "Race night #3"
        && snapshot.Values["rando.preset"].GetString() == "custom" && snapshot.Values["rando.fishing"].GetString() == "on" && snapshot.Values["rando.traps"].GetString() == "on" && snapshot.Values["rando.shops"].GetString() == "on", "randomizer read back");
    // The game writes a new random seed back (Seed= and NewSeed=keep); the launcher shows it and keeps other lines.
    File.WriteAllText(Path.Combine(game, NativeConfig.RandomizerFile), "# mine\n[Randomizer]\nEnabled=on\nSeed=QX7K2M9PAB\nNewSeed=keep\nPreset=everything\n");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["rando.seed"].GetString() == "QX7K2M9PAB" && snapshot.Values["rando.new_seed"].GetString() == "keep" && snapshot.Values["rando.preset"].GetString() == "everything", "a seed the game picked is shown");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["rando.new_seed"] = OptionValue.From("new");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    randoIni = File.ReadAllText(Path.Combine(game, NativeConfig.RandomizerFile));
    Check(randoIni.Contains("# mine") && randoIni.Contains("QX7K2M9PAB") && System.Text.RegularExpressions.Regex.IsMatch(randoIni, @"NewSeed\s*=\s*new"), "new random seed requested, other lines kept");
    Check(NativeConfig.SeedText(new string('a', 80)).Length == 64, "seed capped at 64 characters, as the game");

    // ---- Archipelago: archipelago.ini [Archipelago]; the password goes in encrypted and is never shown again
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["ap.enabled"].GetString() == "off" && snapshot.Values["ap.host"].GetString() == "archipelago.gg" && snapshot.Values["ap.port"].GetString() == "38281"
        && snapshot.Values["ap.slot"].GetString() == "" && snapshot.Values["ap.password"].GetString() == "", "Archipelago off by default, empty slot and password");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["ap.enabled"] = OptionValue.From("on");
    values["ap.host"] = OptionValue.From(" localhost ");
    values["ap.port"] = OptionValue.From("38282");
    values["ap.slot"] = OptionValue.From("Ryu\t1");
    values["ap.password"] = OptionValue.From("launcher-test-pw");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    var apIni = File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile));
    var stored = System.Text.RegularExpressions.Regex.Match(apIni, @"PasswordProtected\s*=\s*(\S+)").Groups[1].Value;
    Check(apIni.Contains("[Archipelago]") && apIni.Contains("Host=localhost") && apIni.Contains("Port=38282") && apIni.Contains("Slot=Ryu1") && !apIni.Contains("launcher-test-pw")
        && stored.Length > 0 && Dpapi.Unprotect(stored) == "launcher-test-pw", "archipelago.ini written; the password only encrypted");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["ap.enabled"].GetString() == "on" && snapshot.Values["ap.slot"].GetString() == "Ryu1" && snapshot.Values["ap.password"].GetString() == NativeConfig.ApPasswordStored, "Archipelago read back; the password shows only that one is saved");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["ap.port"] = OptionValue.From("not a port");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    apIni = File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile));
    Check(apIni.Contains("Port=38281") && apIni.Contains("PasswordProtected=" + stored), "a bad port falls back to the default; an unchanged password stays as stored");
    Check(GameAdapter.TestPassword(adapter.ReadSettings(profile).Values, game) == "launcher-test-pw" && GameAdapter.TestPassword(new Dictionary<string, JsonElement> { ["ap.password"] = OptionValue.From("typed") }, game) == "typed",
        "Test connection sends the stored password when the row shows (saved), else the typed one");
    snapshot = adapter.ReadSettings(profile);
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["ap.password"] = OptionValue.From("");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(!File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile)).Contains(stored), "clearing the row removes the password");

    // ---- Archipelago: DeathLink in archipelago.ini; the progression choice only in the launcher's settings, for the YAML
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["ap.deathlink"].GetString() == "off" && snapshot.Values[ArchipelagoTools.ProgressionId].GetString() == "on"
        && snapshot.Values[ArchipelagoTools.KeyItemsId].GetString() == "shuffled", "DeathLink off, progression on and key items shuffled by default");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["ap.deathlink"] = OptionValue.From("on");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    apIni = File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile));
    Check(System.Text.RegularExpressions.Regex.IsMatch(apIni, @"DeathLink\s*=\s*on") && apIni.Contains("Slot=Ryu1"), "DeathLink=on written to archipelago.ini, other keys kept");
    File.WriteAllText(Path.Combine(game, NativeConfig.ArchipelagoFile), System.Text.RegularExpressions.Regex.Replace(apIni, @"DeathLink\s*=\s*on", "DeathLink=off"));
    Check(adapter.ReadSettings(profile).Values["ap.deathlink"].GetString() == "off", "DeathLink changed by the game reads back");
    snapshot = adapter.ReadSettings(profile);
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values[ArchipelagoTools.ProgressionId] = OptionValue.From("off");
    values[ArchipelagoTools.KeyItemsId] = OptionValue.From("vanilla");
    var apBefore = File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile));
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(File.ReadAllText(Path.Combine(game, NativeConfig.ArchipelagoFile)) == apBefore && !apBefore.Contains("progression", StringComparison.OrdinalIgnoreCase)
        && !apBefore.Contains("keyitems", StringComparison.OrdinalIgnoreCase) && !apBefore.Contains("key_items", StringComparison.OrdinalIgnoreCase)
        && System.Text.RegularExpressions.Regex.IsMatch(File.ReadAllText(Path.Combine(adapter.ProfileDirectory(profile), "settings.json")), "\"ap.progression\":\\s*\"off\"")
        && System.Text.RegularExpressions.Regex.IsMatch(File.ReadAllText(Path.Combine(adapter.ProfileDirectory(profile), "settings.json")), "\"ap.keyitems\":\\s*\"vanilla\""),
        "progression and key items kept in the launcher's settings.json only");
    var reread = new GameAdapter(Path.Combine(root, "data"), game).ReadSettings(profile).Values;
    Check(reread[ArchipelagoTools.ProgressionId].GetString() == "off" && reread[ArchipelagoTools.KeyItemsId].GetString() == "vanilla", "progression and key items read back by a new launcher");

    // ---- Archipelago: the player YAML
    var yamlValues = new Dictionary<string, JsonElement> { ["ap.slot"] = OptionValue.From(" Ryu's 1 "), ["ap.deathlink"] = OptionValue.From("on"), [ArchipelagoTools.ProgressionId] = OptionValue.From("off") };
    Check(GameAdapter.YamlFor(yamlValues) == "# Breath of Fire player options, saved by Breath of Fire Companion.\n"
        + "# To play: generate a room with this file (Archipelago Launcher, Generate), or send it to whoever generates the room.\n"
        + "name: 'Ryu''s 1'\ndescription: Breath of Fire player options saved by Breath of Fire Companion\ngame: Breath of Fire\nrequires:\n"
        + "  version: 0.6.8 # Version of Archipelago required for this yaml to work as expected.\n\nBreath of Fire:\n  key_items: shuffled\n  progression_in_world: 'false'\n  death_link: 'true'\n",
        "player YAML: quoted name, booleans as Archipelago writes them");
    Check(ArchipelagoTools.SlotProblem("") is not null && ArchipelagoTools.SlotProblem(new string('a', 17)) is not null && ArchipelagoTools.SlotProblem("Ryu{number}") is not null
        && ArchipelagoTools.SlotProblem("Who?") is not null && ArchipelagoTools.SlotProblem("Archipelago") is not null && ArchipelagoTools.SlotProblem(new string('a', 16)) is null,
        "slot names Archipelago would change or refuse are refused, not silently changed");
    Check(ArchipelagoTools.YamlFileName("Ryu: A/B") == "Ryu AB.yaml" && ArchipelagoTools.YamlFileName("??") == "player.yaml", "YAML file name made safe for Windows");

    // ---- Archipelago: finding an install, and installing the world into it (temporary folders only)
    var apHome = Path.Combine(root, "ap");
    Directory.CreateDirectory(Path.Combine(root, "not-ap"));
    Check(ArchipelagoTools.Find(new[] { null, "", Path.Combine(root, "missing"), Path.Combine(root, "not-ap"), apHome }) is null, "no Archipelago in folders without its files");
    Directory.CreateDirectory(apHome);
    File.WriteAllBytes(Path.Combine(apHome, "ArchipelagoLauncher.exe"), Array.Empty<byte>());
    Check(ArchipelagoTools.Find(new[] { Path.Combine(root, "not-ap"), apHome + "\\" }) == apHome, "Archipelago found by its launcher, trailing separator dropped");
    var apOther = Path.Combine(root, "ap-other");
    Directory.CreateDirectory(Path.Combine(apOther, "custom_worlds"));
    Check(ArchipelagoTools.IsArchipelagoFolder(apOther) && ArchipelagoTools.Find(ArchipelagoTools.Candidates(apOther)) == apOther, "a custom_worlds folder counts; the remembered folder comes first");
    Check(!ArchipelagoTools.InstallWorld(game, apHome).Ok, "install without archipelago\\bof.apworld in the game folder says so");
    void MakeWorld(string version)
    {
        Directory.CreateDirectory(Path.Combine(game, "archipelago"));
        var world = ArchipelagoTools.WorldSource(game);
        File.Delete(world);
        using var archive = System.IO.Compression.ZipFile.Open(world, System.IO.Compression.ZipArchiveMode.Create);
        using var writer = new StreamWriter(archive.CreateEntry("bof/archipelago.json").Open());
        writer.Write("{\"game\": \"Breath of Fire\", \"world_version\": \"" + version + "\"}");
    }
    MakeWorld("0.1.0");
    var installed = ArchipelagoTools.InstallWorld(game, apHome);
    var target = Path.Combine(apHome, "custom_worlds", ArchipelagoTools.WorldFile);
    Check(installed.Ok && File.ReadAllBytes(target).SequenceEqual(File.ReadAllBytes(ArchipelagoTools.WorldSource(game))) && installed.Message.Contains("Breath of Fire 0.1.0 is installed"),
        "bof.apworld copied into custom_worlds (created)");
    Check(ArchipelagoTools.InstallWorld(game, apHome).Message.Contains("already installed"), "the same world again changes nothing");
    MakeWorld("0.2.0");
    Directory.CreateDirectory(Path.Combine(apHome, "worlds", "bof"));
    installed = ArchipelagoTools.InstallWorld(game, apHome);
    Check(installed.Ok && ArchipelagoTools.WorldVersion(target) == "0.2.0" && installed.Message.Contains("replaced version 0.1.0") && installed.Message.Contains("Warning:"),
        "an older world is replaced, and an unpacked worlds\\bof is warned about");

    // ---- Archipelago: Test connection
    Check(ArchipelagoTools.ServerUris("archipelago.gg", "38281").Select(u => u.ToString()).SequenceEqual(new[] { "wss://archipelago.gg:38281/", "ws://archipelago.gg:38281/" })
        && ArchipelagoTools.ServerUris("ws://localhost:1234", "38281").Single().ToString() == "ws://localhost:1234/"
        && ArchipelagoTools.ServerUris(" archipelago.gg:50000 ", "38281")[0].Port == 50000, "server addresses as the game tries them");
    var closedListener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
    closedListener.Start();
    var closedPort = ((System.Net.IPEndPoint)closedListener.LocalEndpoint).Port;
    closedListener.Stop();
    var timer = Stopwatch.StartNew();
    var unreachable = await ArchipelagoTools.TestConnectionAsync("127.0.0.1", closedPort.ToString(), "Ryu", "", ArchipelagoTools.ConnectTimeout, CancellationToken.None);
    Console.WriteLine("closed port: " + timer.Elapsed.TotalSeconds.ToString("0.0") + " s: " + unreachable.Message);
    Check(!unreachable.Ok && unreachable.Message.StartsWith("Could not reach a room at 127.0.0.1:" + closedPort) && timer.Elapsed < TimeSpan.FromSeconds(11),
        "Test connection to a closed port: plain 'could not reach' within the timeout");
    var silent = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);   // accepts, never answers
    silent.Start();
    try
    {
        timer.Restart();
        var mute = await ArchipelagoTools.TestConnectionAsync("ws://127.0.0.1:" + ((System.Net.IPEndPoint)silent.LocalEndpoint).Port, "", "Ryu", "", TimeSpan.FromSeconds(2), CancellationToken.None);
        Console.WriteLine("silent server: " + timer.Elapsed.TotalSeconds.ToString("0.0") + " s: " + mute.Message);
        Check(!mute.Ok && mute.Message.Contains("did not answer within 2 seconds") && timer.Elapsed < TimeSpan.FromSeconds(5),
            "a server that never answers ends within the timeout with a plain message");
    }
    finally { silent.Stop(); }
    Check(!(await ArchipelagoTools.TestConnectionAsync("https://archipelago.gg/room/abc", "38281", "Ryu", "", ArchipelagoTools.ConnectTimeout, CancellationToken.None)).Message.Contains("reach"),
        "a pasted web link is explained, not tried");
    Check(ArchipelagoTools.Refusal(new[] { "InvalidSlot" }, "Ryu", "x:1").Contains("no player named \"Ryu\"") && ArchipelagoTools.Refusal(new[] { "InvalidPassword" }, "Ryu", "x:1").Contains("password is wrong")
        && ArchipelagoTools.Refusal(new[] { "InvalidGame" }, "Ryu", "x:1").Contains("not a Breath of Fire player"), "refusals in plain words");
    // A real room (Archipelago's MultiServer): BOF_AP_SERVER=host:port, BOF_AP_SLOT, BOF_AP_PASSWORD.
    if (Environment.GetEnvironmentVariable("BOF_AP_SERVER") is { Length: > 0 } apServer)
    {
        var apSlot = Environment.GetEnvironmentVariable("BOF_AP_SLOT") ?? "";
        var apPassword = Environment.GetEnvironmentVariable("BOF_AP_PASSWORD") ?? "";
        var good = await ArchipelagoTools.TestConnectionAsync(apServer, "38281", apSlot, apPassword, ArchipelagoTools.ConnectTimeout, CancellationToken.None);
        Console.WriteLine("real room: " + good.Message);
        Check(good.Ok && good.Message.Contains("(Breath of Fire)"), "Test connection to a real room connects");
        var badSlot = await ArchipelagoTools.TestConnectionAsync(apServer, "38281", "NoSuchSlot", apPassword, ArchipelagoTools.ConnectTimeout, CancellationToken.None);
        Console.WriteLine("real room, wrong slot: " + badSlot.Message);
        Check(!badSlot.Ok && badSlot.Message.Contains("no player named"), "a real room refuses a wrong slot in plain words");
        var badPassword = await ArchipelagoTools.TestConnectionAsync(apServer, "38281", apSlot, apPassword + "-wrong", ArchipelagoTools.ConnectTimeout, CancellationToken.None);
        Console.WriteLine("real room, wrong password: " + badPassword.Message);
        Check(!badPassword.Ok && badPassword.Message.Contains("password is wrong"), "a real room refuses a wrong password in plain words");
    }
    else skipped.Add("Test connection against a real room (set BOF_AP_SERVER=host:port, BOF_AP_SLOT, BOF_AP_PASSWORD)");

    // ---- keys: hotkeys, save-state slots and the keyboard pad, all by press-a-key rows
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["key.turbo"].GetString() == "Tab" && snapshot.Values["key.save3"].GetString() == "Shift+F3" && snapshot.Values["pad.a"].GetString() == "X", "key defaults without the files");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["key.turbo"] = OptionValue.From("Space");
    values["key.save3"] = OptionValue.From("Ctrl+3");
    values["pad.a"] = OptionValue.From("Return");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    ini = File.ReadAllText(Path.Combine(game, "config.ini"));
    ini = ini.Replace(" = ", "="); Check(ini.Contains("Turbo=Space") && ini.Contains("Save=Shift+F1,Shift+F2,Ctrl+3,Shift+F4"), "hotkey and slot list written to [KeyMap]");
    var pad = File.ReadAllText(Path.Combine(game, NativeConfig.KeybindsFile));
    pad = pad.Replace(" = ", "="); Check(pad.Contains("[player1]") && pad.Contains("a=Return") && pad.Contains("select=Right Shift"), "keybinds.ini written with every pad key");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["key.turbo"].GetString() == "Space" && snapshot.Values["key.save3"].GetString() == "Ctrl+3" && snapshot.Values["pad.a"].GetString() == "Return", "keys read back");
    // the save-state menu and rewind moved to F7 and F8: once, and only from the keys the game shipped with
    (GameAdapter Adapter, string Ini) KeyGame(string name, string text)
    {
        var folder = Path.Combine(root, name);
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, GameProcess.ExeName), Array.Empty<byte>());
        File.WriteAllText(Path.Combine(folder, "config.ini"), text);
        return (new GameAdapter(Path.Combine(root, name + "-data"), folder), Path.Combine(folder, "config.ini"));
    }
    void SaveKey(GameAdapter to, string id, string key)
    {
        var was = to.ReadSettings(profile);
        var next = was.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
        next[id] = OptionValue.From(key);
        to.ApplySettings(profile, next, was.Revision);
    }
    var (oldKeys, oldIni) = KeyGame("oldkeys", "[KeyMap]\nLoad = F1,F2,F3,F4,F5,F6,F7,F8,F9,F10\nRewind = Backspace\nSaveStateMenu = F11\nPause = Shift+P\n");
    var oldRead = oldKeys.ReadSettings(profile).Values;
    Check(oldRead["key.rewind"].GetString() == "F8" && oldRead["key.statemenu"].GetString() == "F7" && !oldRead.ContainsKey("key.load5"), "an old file shows F7 and F8, and keys for slots 1 to 4 only");
    SaveKey(oldKeys, "key.load2", "Home");
    var movedText = File.ReadAllText(oldIni).Replace(" = ", "=");
    Check(movedText.Contains("Rewind=F8\n") && movedText.Contains("SaveStateMenu=F7\n") && movedText.Contains("KeyMapVersion=2") && movedText.Replace(" ", "").Contains("Load=F1,Home,F3,F4,F5,F6,F7,F8,F9,F10"), "saving a key writes the moved keys, the file's key version and the rest of the slot list");
    SaveKey(oldKeys, "key.rewind", "Backspace");
    Check(oldKeys.ReadSettings(profile).Values["key.rewind"].GetString() == "Backspace", "Backspace chosen again afterwards stays");
    var ownRead = KeyGame("ownkeys", "[KeyMap]\nRewind = Home\nSaveStateMenu = F11\nPause = F7\n").Adapter.ReadSettings(profile).Values;
    Check(ownRead["key.rewind"].GetString() == "Home" && ownRead["key.statemenu"].GetString() == "F11", "the player's own keys stay, and a key in use is not taken");
    // the party rotate keys: config.ini [Controller] Action2Key / Action3Key as SDL scancodes (E and Q when absent)
    Check(snapshot.Values["rotate.key"].GetString() == "E" && snapshot.Values["rotate.key.back"].GetString() == "Q", "rotate keys default to E and Q");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["rotate.key"] = OptionValue.From("W");
    values["rotate.key.back"] = OptionValue.From(KeyNames.None);
    adapter.ApplySettings(profile, values, snapshot.Revision);
    ini = File.ReadAllText(Path.Combine(game, "config.ini")).Replace(" = ", "=");
    Check(ini.Contains("Action2Key=26") && ini.Contains("Action3Key=0"), "rotate keys written as scancodes (W = 26, none = 0)");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["rotate.key"].GetString() == "W" && snapshot.Values["rotate.key.back"].GetString() == KeyNames.None, "rotate keys read back");

    // ---- inventory and bug-fix rows: one word file each, original by default
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["items.full_bag"].GetString() == "off" && snapshot.Values["fix.nina_exp"].GetString() == "original" && snapshot.Values["fix.damage_overflow"].GetString() == "off"
        && snapshot.Values["items.auto_sort"].GetString() == "off" && snapshot.Values["menu.equip"].GetString() == "on" && snapshot.Values["menu.acc_help"].GetString() == "on" && snapshot.Values["menu.take_off"].GetString() == "off", "inventory and fix rows default to the original; equip compare on");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["items.full_bag"] = OptionValue.From("on");
    values["fix.nina_exp"] = OptionValue.From("smooth");
    values["fix.damage_overflow"] = OptionValue.From("on");
    values["items.auto_sort"] = OptionValue.From("on");
    values["menu.equip"] = OptionValue.From("off");
    values["menu.acc_help"] = OptionValue.From("off");
    values["menu.take_off"] = OptionValue.From("on");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(File.ReadAllText(Path.Combine(game, "bag_sort.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "menu_equip.txt")).Trim() == "off", "bag_sort.txt and menu_equip.txt written");
    Check(File.ReadAllText(Path.Combine(game, "menu_acchelp.txt")).Trim() == "off" && File.ReadAllText(Path.Combine(game, "menu_takeoff.txt")).Trim() == "on", "menu_acchelp.txt and menu_takeoff.txt written");
    Check(File.ReadAllText(Path.Combine(game, "full_bag.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "nina_exp.txt")).Trim() == "smooth" && File.ReadAllText(Path.Combine(game, "fix_damage_overflow.txt")).Trim() == "on", "the words the game reads are written");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["items.full_bag"].GetString() == "on" && snapshot.Values["fix.nina_exp"].GetString() == "smooth"
        && snapshot.Values["items.auto_sort"].GetString() == "on" && snapshot.Values["menu.equip"].GetString() == "off", "inventory, sort, equip and fix rows read back");

    // ---- gameplay switches (src/bof_defx.c): one word file each, original by default
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["play.shared_exp"].GetString() == "off" && snapshot.Values["play.uncap"].GetString() == "off" && snapshot.Values["play.party_rotate"].GetString() == "off", "gameplay switches default to the original");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["play.shared_exp"] = OptionValue.From("on");
    values["play.uncap"] = OptionValue.From("on");
    values["play.party_rotate"] = OptionValue.From("on");
    Check(snapshot.Values["battle.god_mode"].GetString() == "off" && snapshot.Values["battle.max_stats"].GetString() == "off", "the cheats are off by default");
    values["battle.god_mode"] = OptionValue.From("on"); values["battle.max_stats"] = OptionValue.From("on"); values["battle.exp"] = OptionValue.From("max"); values["battle.boss_exp"] = OptionValue.From("1");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(File.ReadAllText(Path.Combine(game, "god_mode.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "max_stats.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "exp.txt")).Trim() == "max" && File.ReadAllText(Path.Combine(game, "boss_exp.txt")).Trim() == "1", "the cheat words the game reads are written");
    Check(File.ReadAllText(Path.Combine(game, "shared_exp.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "uncap.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "party_rotate.txt")).Trim() == "on", "the gameplay words the game reads are written");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["play.shared_exp"].GetString() == "on" && snapshot.Values["play.uncap"].GetString() == "on" && snapshot.Values["play.party_rotate"].GetString() == "on", "gameplay switches read back");

    // ---- Definitive Edition switches (src/bof_definitive.c) and the new choices of shared EXP and party rotate
    Check(snapshot.Values["play.de_field"].GetString() == "off" && snapshot.Values["play.de_fusion"].GetString() == "original" && snapshot.Values["play.de_ngplus"].GetString() == "off" && snapshot.Values["play.de_balance"].GetString() == "off" && snapshot.Values["play.de_levels"].GetString() == "off" && snapshot.Values["play.de_art"].GetString() == "off", "Definitive switches default to the original");
    values = snapshot.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
    values["play.shared_exp"] = OptionValue.From("pool");
    values["play.party_rotate"] = OptionValue.From("lr");
    values["game.quit_pad"] = OptionValue.From("select_start");
    values["play.de_field"] = OptionValue.From("on");
    values["play.de_fusion"] = OptionValue.From("definitive");
    values["play.de_ngplus"] = OptionValue.From("on");
    values["play.de_balance"] = OptionValue.From("on");
    values["play.de_levels"] = OptionValue.From("on");
    values["play.de_art"] = OptionValue.From("on");
    adapter.ApplySettings(profile, values, snapshot.Revision);
    Check(File.ReadAllText(Path.Combine(game, "shared_exp.txt")).Trim() == "pool" && File.ReadAllText(Path.Combine(game, "party_rotate.txt")).Trim() == "lr", "pool and L and R written");
    Check(File.ReadAllText(Path.Combine(game, "quit_pad.txt")).Trim() == "select_start", "quit with controller written");
    Check(File.ReadAllText(Path.Combine(game, "de_field.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "de_fusion.txt")).Trim() == "definitive" && File.ReadAllText(Path.Combine(game, "de_ngplus.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "de_balance.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "de_levels.txt")).Trim() == "on" && File.ReadAllText(Path.Combine(game, "de_art.txt")).Trim() == "on", "Definitive words written");
    snapshot = adapter.ReadSettings(profile);
    Check(snapshot.Values["play.shared_exp"].GetString() == "pool" && snapshot.Values["play.party_rotate"].GetString() == "lr" && snapshot.Values["play.de_field"].GetString() == "on"
        && snapshot.Values["play.de_fusion"].GetString() == "definitive" && snapshot.Values["play.de_ngplus"].GetString() == "on" && snapshot.Values["play.de_balance"].GetString() == "on", "Definitive switches read back");

    // ---- RetroAchievements: blocked by a translation only
    Check(adapter.BlockedReason(profile, new Dictionary<string, JsonElement> { [NativeConfig.LanguageId] = OptionValue.From("fr") })!.Contains("Français"), "translation blocks achievements, by name");
    Check(adapter.BlockedReason(profile, new Dictionary<string, JsonElement> { [NativeConfig.LanguageId] = OptionValue.From("en") }) is null, "English keeps achievements");
    Check(adapter.BlockedReason(profile, new Dictionary<string, JsonElement> { [NativeConfig.LanguageId] = OptionValue.From("en-definitive") })!.Contains("rewritten story"), "the Definitive script blocks achievements, by name");
    Check(adapter.CredentialStore(profile) is not null, "token store beside the game");
    if (haveRom)
    {
        var reference = adapter.GameFor(profile, adapter.ReadSettings(profile).Values)!;
        Check(reference.GameId == 449 && reference.Hash == RomCheck.Md5, "game 449 with the USA hash");
        var plan = adapter.BuildLaunchPlan(profile, adapter.ReadSettings(profile).Values, false);
        Check(plan.Arguments.SequenceEqual(new[] { "--no-launcher", "--rom", rom! }) && plan.WorkingDirectory == game, "launch: the game with --rom, in its folder");
    }

    // ---- languages
    var junk = Path.Combine(root, "junk.ips");
    File.WriteAllBytes(junk, Encoding.ASCII.GetBytes("PATCH").Concat(new byte[] { 0, 0, 0x10, 0, 1, 0xAA }).Concat(Encoding.ASCII.GetBytes("EOF")).ToArray());
    Check(Translations.ApplyIps(new byte[16], File.ReadAllBytes(junk))[0x10] == 0xAA, "IPS record past the end grows the image");
    Check(Translations.ApplyIps(new byte[4], Encoding.ASCII.GetBytes("PATCH").Concat(new byte[] { 0, 0, 1, 0, 0, 0, 2, 7 }).Concat(Encoding.ASCII.GetBytes("EOF")).ToArray()).SequenceEqual(new byte[] { 0, 7, 7, 0 }), "IPS RLE record");
    try { Translations.ApplyIps(new byte[4], Encoding.ASCII.GetBytes("NOTAPATCH")); Check(false, "non-IPS refused"); }
    catch (InvalidDataException) { checks++; }
    var languages = adapter.Languages(profile);
    Check(languages.Count == 8 && languages[0].Ready && languages.Skip(1).All(l => !l.Ready && !l.KeepsAchievements), "English ready; six translations and the Definitive script need patches and turn achievements off");
    if (haveRom)
    {
        try { LanguagePatches.Add(adapter, profile, junk); Check(false, "junk patch refused"); }
        catch (InvalidDataException error) { Check(error.Message.Contains("does not make any translation"), "junk patch refused with the reason"); }
        if (patches is not null && Directory.Exists(patches))
        {
            var codes = new List<string>();
            foreach (var file in Directory.EnumerateFiles(patches, "*.ips").OrderBy(f => f))
                codes.Add(LanguagePatches.Add(adapter, profile, file).Code);
            Check(codes.Distinct().OrderBy(c => c, StringComparer.Ordinal).SequenceEqual(new[] { "en-definitive", "es", "fr", "fr-wotg", "it", "it-b", "pt-BR" }), "the seven patches identified (other releases of one may sit beside it): " + string.Join(",", codes));
            Check(adapter.Languages(profile).All(l => l.Ready), "all eight ready once their patches are in");
            Check(!adapter.CheckReady(profile, adapter.ReadSettings(profile).Values).Summary.Contains("needs its patch"), "no missing-patch note");
        }
        else skipped.Add("patch identification (set BOF_LANGUAGES to the folder holding the seven .ips)");
    }

    // ---- the Definitive Edition page: one button on, one off, and the story row that is the language
    {
        string Word(string file) => File.ReadAllText(Path.Combine(game, file)).Trim();
        var gone = Path.Combine(game, "languages", "none"); // a folder is not a patch: ignored
        Directory.CreateDirectory(gone);
        var hasPatch = adapter.InstalledFor(adapter.ReadSettings(profile).Values).Languages.Contains(Translations.DefinitiveScript);
        void Set(string id, string value) { var now = adapter.ReadSettings(profile); var v = now.Values.ToDictionary(p => p.Key, p => p.Value.Clone()); v[id] = OptionValue.From(value); adapter.ApplySettings(profile, v, now.Revision); }
        Set("rando.enabled", "off"); Set("ap.enabled", "off");
        adapter.ApplyDefinitive(profile, story: true);
        Check(adapter.TurnDefinitiveOff(profile).Succeeded && Word("de_names.txt") == "off" && Word("de_levels.txt") == "off" && Word("de_fusion.txt") == "original" && Word("de_art.txt") == "off" && Word("shared_exp.txt") == "off" && Word("party_rotate.txt") == "off", "everything Definitive off");
        Check(adapter.ApplyDefinitive(profile, story: false).Succeeded && Word("de_balance.txt") == "on" && Word("de_ngplus.txt") == "on" && Word("shared_exp.txt") == "pool" && Word("party_rotate.txt") == "lr", "the gameplay on");
        Check(adapter.ReadSettings(profile).Values[NativeConfig.LanguageId].GetString() == "en" && Word("de_art.txt") == (hasPatch ? "on" : "off"), "the story stays, the art follows the patch");
        Check(adapter.BlockedReason(profile, adapter.ReadSettings(profile).Values) is null, "the gameplay alone keeps achievements");
        Check(adapter.ApplyDefinitive(profile, story: true).Succeeded && Word("language.txt") == "en-definitive" && adapter.ReadSettings(profile).Values[NativeConfig.DeScriptId].GetString() == "on", "the story is the language, and its row shows it");
        Set(NativeConfig.DeScriptId, "off");
        Check(Word("language.txt") == "en", "story off is English");
        Set(NativeConfig.DeScriptId, "on");
        Check(Word("language.txt") == "en-definitive", "story on is the Definitive script");
        Set(NativeConfig.LanguageId, "fr");
        Check(Word("language.txt") == "fr" && adapter.ReadSettings(profile).Values[NativeConfig.DeScriptId].GetString() == "off", "another language turns the story row off");
        if (haveRom)
        {
            Check(adapter.AddDefinitivePatch(profile, junk)!.Contains("version 4.1"), "a wrong .ips is refused in words");
            if (patches is not null && Directory.Exists(patches))
            {
                var french = Directory.EnumerateFiles(patches, "*.ips").First(f => Translations.Identify(RomCheck.ReadData(rom!), File.ReadAllBytes(f))?.Code == "fr");
                Check(adapter.AddDefinitivePatch(profile, french)!.Contains("Français"), "a translation is named, not added as the hack");
            }
        }
        Check(adapter.Definition.Options.Select(o => o.Section).Distinct().Take(2).SequenceEqual(new[] { "Game", "Definitive Edition" }), "the page comes right after Game");
        adapter.TurnDefinitiveOff(profile);
        Set(NativeConfig.LanguageId, "en");
        Check(adapter.CheckReady(profile, adapter.ReadSettings(profile).Values).Summary.Contains("Definitive Edition: off (it is supported") || !haveRom, "the Play page says it is supported");
    }

    // ---- settings that rule each other out (Conflicts.cs)
    {
        var defaults = adapter.Definition.Options.ToDictionary(o => o.Id, o => o.DefaultValue.Clone(), StringComparer.Ordinal);
        var all = new InstalledFiles(new[] { "en-definitive", "fr", "es" }, true);
        var none = new InstalledFiles(Array.Empty<string>(), false);
        IReadOnlyDictionary<string, SettingNote> With(InstalledFiles files, params (string Id, string Value)[] set)
        {
            var v = new Dictionary<string, JsonElement>(defaults, StringComparer.Ordinal);
            foreach (var (id, value) in set) v[id] = v[id].ValueKind is JsonValueKind.True or JsonValueKind.False ? OptionValue.From(value == "true") : OptionValue.From(value);
            var result = Conflicts.For(v, files);
            foreach (var id in result.Keys) Check(defaults.ContainsKey(id), "a rule names a real setting: " + id);
            return result;
        }
        bool Blocked(IReadOnlyDictionary<string, SettingNote> notes, string id) => notes.TryGetValue(id, out var n) && n.Blocks;
        bool Noted(IReadOnlyDictionary<string, SettingNote> notes, string id) => notes.TryGetValue(id, out var n) && !n.Blocks;
        var n = With(none);
        Check(Blocked(n, "play.de_script") && Blocked(n, "play.de_art") && !n.ContainsKey("play.de_names") && Blocked(n, "battle.ui") && Blocked(n, "battle.portraits") && Blocked(n, "battle.icons"), "without the .ips or the GBA ROM their rows are greyed, the rest is not");
        n = With(none, ("play.de_art", "on"), ("battle.ui", "gba"));
        Check(Noted(n, "play.de_art") && Noted(n, "battle.ui"), "one left on can still be turned off");
        n = With(all);
        Check(!Blocked(n, "play.de_script") && !n.ContainsKey("play.de_art") && !Blocked(n, "battle.ui") && !Blocked(n, "retroachievements.enabled"), "with the files in place nothing of them is greyed");
        n = With(all, ("language", "en-definitive"));
        Check(Blocked(n, "play.de_names") && Blocked(n, "retroachievements.enabled") && Noted(n, "language"), "the rewritten story: names follow it, achievements off");
        n = With(none, ("language", "en-definitive"));
        Check(!n.ContainsKey("play.de_names") && n["language"].Text.Contains("4.1 .ips"), "without its patch the script is not running, and the page says what is missing");
        n = With(all, ("language", "fr"), ("play.de_art", "on"));
        Check(Blocked(n, "play.de_names") && Noted(n, "play.de_art") && Noted(n, "play.de_balance"), "French: English-only names greyed, portraits noted");
        n = With(all, ("language", "es"), ("play.de_art", "on"));
        Check(Blocked(n, "play.de_names") && !n.ContainsKey("play.de_art"), "Spanish leaves room for the portraits");
        n = With(all, ("battle.portraits", "gba"));
        Check(Noted(n, "play.de_art") && !n.ContainsKey("battle.gba_colors"), "GBA faces win over the Definitive ones");
        Check(!With(all, ("battle.icons", "gba")).ContainsKey("battle.gba_colors"), "GBA colours apply to the icons alone");
        n = With(all, ("play.de_levels", "on"));
        Check(Blocked(n, "fix.nina_exp"), "Definitive levels rules out Nina's EXP fix");
        n = With(all, ("ap.enabled", "on"), ("rando.enabled", "on"));
        Check(Blocked(n, "rando.enabled") && Blocked(n, "rando.shops") && Blocked(n, "retroachievements.enabled") && !n.ContainsKey("ap.slot"), "Archipelago rules out the randomizer and achievements");
        n = With(all, ("rando.enabled", "on"));
        Check(!Blocked(n, "rando.enabled") && Blocked(n, "retroachievements.enabled") && Blocked(n, "rando.traps") && Noted(n, "play.de_balance"), "the randomizer rules out achievements; the balance keeps the rest");
        {
            var controller = new LauncherController(adapter);
            controller.SetOption("ap.enabled", OptionValue.From("on"));
            var seen = controller.CheckAvailability();
            Check(seen.Options.ContainsKey("rando.enabled") && seen.Notes.ContainsKey("ap.enabled") && controller.AvailabilityError is null, "the launcher greys them out from the current values: " + controller.AvailabilityError);
        }
        n = With(all, ("rando.preset", "custom"));
        Check(!n.ContainsKey("rando.traps"), "Custom frees its three rows");
        n = With(all, ("video.widescreen", "false"), ("video.shader", "assets/shaders/crt-soft.glslp"), ("video.smooth_motion", "on"), ("play.party_rotate", "on"), ("speedrun.timer", "both"));
        Check(Blocked(n, "video.widescreen_shape") && Blocked(n, "video.smooth_motion") && Noted(n, "video.shader") && !n.ContainsKey("rotate.key") && !n.ContainsKey("speedrun.start"), "rows that belong to another setting follow it");
    }

    // ---- music: import a pack of silent tracks under foreign names
    var pack = Path.Combine(root, "pack");
    Directory.CreateDirectory(pack);
    byte[] Silent() { var t = new byte[8 + 44100 * 4]; "MSU1"u8.CopyTo(t); return t; }
    File.WriteAllBytes(Path.Combine(pack, "16 - Starting the Journey.pcm"), Silent());
    File.WriteAllBytes(Path.Combine(pack, "track19.pcm"), Silent());
    File.WriteAllBytes(Path.Combine(pack, "bof_msu-38.pcm"), Silent());
    File.WriteAllBytes(Path.Combine(pack, "bof_msu-99.pcm"), Silent());
    File.WriteAllText(Path.Combine(pack, "readme.txt"), "made up");
    var status = await MusicPackImporter.ImportAsync(adapter, profile, pack, null, CancellationToken.None);
    var music = adapter.MusicDirectory(profile);
    Check(status.Found.SequenceEqual(new[] { 16, 19, 38 }) && File.Exists(Path.Combine(music, "bof-16.pcm")) && File.Exists(Path.Combine(music, "bof-38.pcm")), "tracks found by number and named for the game: " + string.Join(",", status.Found) + " ignored " + string.Join("; ", status.Ignored));
    Check(status.Missing.Count == 49 && status.Ignored.Count == 2, "49 missing; the unknown track and the readme ignored");
    Check(status.Summary(adapter.Tracks.Count).Contains("3 of 52"), "summary counts the game's 52 tracks: " + status.Summary(adapter.Tracks.Count));

    if (exe is not null && File.Exists(exe) && haveRom)
    {
        // The game, started on this folder as its data folder, finds exactly the tracks the launcher wrote.
        File.WriteAllText(Path.Combine(game, "music.txt"), "pack\n");
        File.WriteAllText(Path.Combine(game, "language.txt"), "en\n");
        var start = new ProcessStartInfo(exe) { RedirectStandardError = true, RedirectStandardOutput = true, UseShellExecute = false };
        foreach (var a in new[] { "--no-launcher", "--rom", rom!, "--data-dir", game, "--unpaced", "--exit-at-frame", "120" }) start.ArgumentList.Add(a);
        start.Environment["SDL_AUDIODRIVER"] = "dummy"; start.Environment["SDL_VIDEODRIVER"] = "dummy";
        start.Environment.Remove("SNESRECOMP_MSU1");
        using var process = Process.Start(start)!;
        var stdout = process.StandardOutput.ReadToEndAsync();
        var stderr = await process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(120_000)) { process.Kill(true); throw new Exception("FAIL: the game did not finish 120 frames"); }
        var line = (stderr + await stdout).Split('\n').FirstOrDefault(l => l.StartsWith("[music]"))?.Trim() ?? "(no [music] line)";
        Check(line.StartsWith("[music] Music pack: 3 of 52 tracks"), "the game finds the imported tracks: " + line);
    }
    else skipped.Add("game round trip (set BOF_EXE to the built game and BOF_ROM)");

    // ---- issue 14: RecompLauncher and Quiver start the game with recompdata as its data folder; the Companion uses the same one
    {
        const string Ini = "[Graphics]\nWindowScale = 3\nFullscreen = 0\n\n[Sound]\nVolume = 100\n";
        byte[] used = new byte[8192], blank = new byte[8192];
        "CAPCOM!!"u8.CopyTo(used.AsSpan(16));
        (GameAdapter Adapter, string Folder, string Data) Copy(string name, Action<string, string> fill, string? data = null)
        {
            var folder = Path.Combine(root, name);
            var inner = data ?? Path.Combine(folder, DataFolder.Name);
            Directory.CreateDirectory(Path.Combine(folder, "saves"));
            Directory.CreateDirectory(Path.Combine(inner, "saves"));
            File.WriteAllBytes(Path.Combine(folder, GameProcess.ExeName), Array.Empty<byte>());
            fill(folder, inner);
            return (new GameAdapter(Path.Combine(root, name.Replace('/', '-') + "-settings"), folder), folder, inner);
        }
        Dictionary<string, System.Text.Json.JsonElement> With(SettingsSnapshot from, string id, System.Text.Json.JsonElement value)
        {
            var next = from.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
            next[id] = value;
            return next;
        }

        // The player's case: played through Quiver, then the Companion opened.
        var (quiver, home, data) = Copy("quiver", (folder, inner) =>
        {
            File.WriteAllText(Path.Combine(folder, "config.ini"), Ini);
            File.WriteAllText(Path.Combine(inner, "config.ini"), Ini.Replace("WindowScale = 3", "WindowScale = 5"));
            File.WriteAllText(Path.Combine(inner, "run.txt"), "hold\n");
            File.WriteAllBytes(Path.Combine(folder, "saves", "save.srm"), blank);
            File.WriteAllBytes(Path.Combine(inner, "saves", "save.srm"), used);
            if (haveRom) File.WriteAllText(Path.Combine(inner, "rom.cfg"), rom + "\n");
        });
        var seen = quiver.ReadSettings(profile);
        Check(quiver.CurrentData(profile) == data && seen.Values["video.scale"].GetInt32() == 5, "Quiver: the settings in recompdata are the ones shown");
        Check(quiver.SaveSources(profile).Single() == Path.Combine(data, "saves") && quiver.MusicDirectory(profile) == Path.Combine(data, "music"), "Quiver: saves and music from recompdata");
        if (haveRom) Check(seen.Values[GameAdapter.RomId].GetString() == rom, "Quiver: the ROM it started the game with is known");
        var outside = File.ReadAllText(Path.Combine(home, "config.ini"));
        quiver.ApplySettings(profile, With(seen, "video.scale", OptionValue.From(4)), seen.Revision);
        Check(File.ReadAllText(Path.Combine(data, "config.ini")).Contains("WindowScale = 4") && File.ReadAllText(Path.Combine(home, "config.ini")) == outside, "Quiver: a change is written to recompdata only");
        if (haveRom)
        {
            var plan = quiver.BuildLaunchPlan(profile, quiver.ReadSettings(profile).Values, false);
            Check(string.Join("|", plan.Arguments) == string.Join("|", "--no-launcher", "--rom", rom, "--data-dir", data), "Quiver: Play starts the game on recompdata");
            if (exe is not null && File.Exists(exe))
            {
                // The real game with exactly those arguments: it reads and rewrites recompdata, keeps the save, and leaves the game folder alone.
                var before = Directory.EnumerateFiles(home).Select(f => f + File.GetLastWriteTimeUtc(f).Ticks).Order().ToArray();
                var start = new ProcessStartInfo(exe) { UseShellExecute = false, RedirectStandardError = true, RedirectStandardOutput = true };
                foreach (var a in plan.Arguments.Concat(new[] { "--unpaced", "--exit-at-frame", "120" })) start.ArgumentList.Add(a);
                start.Environment["SDL_AUDIODRIVER"] = "dummy"; start.Environment["SDL_VIDEODRIVER"] = "dummy";
                using var process = Process.Start(start)!;
                var output = process.StandardOutput.ReadToEndAsync();
                await process.StandardError.ReadToEndAsync(); await output;
                if (!process.WaitForExit(120_000)) { process.Kill(true); throw new Exception("FAIL: the game did not finish 120 frames"); }
                Check(process.ExitCode == 0 && File.Exists(Path.Combine(data, "last_run_report.json")), "the game runs on recompdata");
                Check(File.ReadAllBytes(Path.Combine(data, "saves", "save.srm")).AsSpan().IndexOf("CAPCOM!!"u8) >= 0
                    && Directory.EnumerateFiles(home).Select(f => f + File.GetLastWriteTimeUtc(f).Ticks).Order().SequenceEqual(before), "the save is kept; the game folder is untouched");
            }
        }

        // Saves in both places: asked once, nothing changed, and either answer is followed.
        var (both, bothHome, bothData) = Copy("both", (folder, inner) =>
        {
            File.WriteAllText(Path.Combine(folder, "config.ini"), Ini);
            File.WriteAllText(Path.Combine(inner, "config.ini"), Ini.Replace("WindowScale = 3", "WindowScale = 5"));
            if (haveRom) File.WriteAllText(Path.Combine(inner, "rom.cfg"), rom + "\n");
            File.WriteAllBytes(Path.Combine(folder, "saves", "save.srm"), used);
            File.WriteAllBytes(Path.Combine(inner, "saves", "save0.sav"), blank);
        });
        var ask = both.ReadSettings(profile);
        Check(both.Definition.Options.Any(option => option.Id == GameAdapter.DataId), "both: the choice is offered");
        if (haveRom) Check(both.CheckReady(profile, ask.Values) is { Ready: false } no && no.Summary.Contains("two places"), "both: Play asks which saves to use");
        both.ApplySettings(profile, With(ask, GameAdapter.DataId, OptionValue.From(DataFolder.Game)), ask.Revision);
        var own = both.ReadSettings(profile);
        Check(own.Values["video.scale"].GetInt32() == 3 && both.CurrentData(profile) == bothHome, "both: this game's folder chosen");
        if (haveRom) Check(both.CheckReady(profile, own.Values).Ready && !both.BuildLaunchPlan(profile, own.Values, false).Arguments.Contains("--data-dir"), "both: then Play starts as before");
        both.ApplySettings(profile, With(own, GameAdapter.DataId, OptionValue.From(DataFolder.Launcher)), own.Revision);
        var theirs = both.ReadSettings(profile);
        Check(theirs.Values["video.scale"].GetInt32() == 5 && both.CurrentData(profile) == bothData, "both: the launcher's folder chosen");
        if (haveRom) Check(both.CheckReady(profile, theirs.Values).Ready, "both: ready once chosen");
        Check(File.ReadAllText(Path.Combine(bothHome, "config.ini")) == Ini && File.ReadAllText(Path.Combine(bothData, "config.ini")).Contains("WindowScale = 5")
            && File.Exists(Path.Combine(bothHome, "saves", "save.srm")) && File.Exists(Path.Combine(bothData, "saves", "save0.sav")), "both: choosing changes neither folder");

        // Only the game folder has saves: those are used. No saves: where the settings are, or a launcher's still empty folder in a fresh copy.
        var (_, mine, _) = Copy("mine", (folder, inner) => { File.WriteAllText(Path.Combine(inner, "config.ini"), Ini); File.WriteAllBytes(Path.Combine(folder, "saves", "save.srm"), used); });
        Check(DataFolder.For(mine, null) == new DataFolder.Choice(mine, false), "saves only in the game folder: used without asking");
        var (_, old, _) = Copy("old", (folder, _) => File.WriteAllText(Path.Combine(folder, "config.ini"), Ini));
        Check(DataFolder.For(old, null).Folder == old, "an empty recompdata does not hide the game folder's settings");
        var (fresh, freshHome, freshData) = Copy("fresh", (folder, _) => File.WriteAllText(Path.Combine(folder, "config.default.ini"), Ini));
        var first = fresh.ReadSettings(profile);
        fresh.ApplySettings(profile, With(first, "video.scale", OptionValue.From(4)), first.Revision);
        Check(File.ReadAllText(Path.Combine(freshData, "config.ini")).Contains("WindowScale = 4") && !File.Exists(Path.Combine(freshHome, "config.ini")), "a fresh launcher copy: the first setting goes to recompdata, from the shipped defaults");
        var outer = Path.Combine(root, "appimage", DataFolder.Name);
        var (_, nested, _) = Copy("appimage/" + DataFolder.Name + "/breath-of-fire-recomp", (_, inner) => File.WriteAllText(Path.Combine(inner, "config.ini"), Ini), outer);
        Check(DataFolder.LauncherFolder(nested) == outer && DataFolder.For(nested, null).Folder == outer, "the AppImage's own copy inside recompdata uses recompdata");
        Check(DataFolder.LauncherFolder(game) is null && adapter.CurrentData(profile) == adapter.CurrentFolder(profile)
            && adapter.Definition.Options.All(option => option.Id != GameAdapter.DataId), "without recompdata nothing changes and no choice is shown");
    }

    // ---- Report a problem (snesrecomp docs/PROBLEM_REPORTS.md): the switch and the key, on and F9 in a config.ini that has neither
    {
        var (reports, reportIni) = KeyGame("reports", "[General]\nAutosave = 0\n\n[KeyMap]\nRewind = F8\nKeyMapVersion = 2\n");
        var was = reports.ReadSettings(profile);
        Check(was.Values["game.problem_reports"].GetBoolean() && was.Values["key.report"].GetString() == "F9", "problem reports: on, with F9, by default");
        var next = was.Values.ToDictionary(pair => pair.Key, pair => pair.Value.Clone());
        next["game.problem_reports"] = OptionValue.From(false);
        next["key.report"] = OptionValue.From("F10");
        reports.ApplySettings(profile, next, was.Revision);
        var text = File.ReadAllText(reportIni).Replace(" ", "");
        Check(text.Contains("ProblemReports=0") && text.Contains("ReportProblem=F10") && text.Contains("Rewind=F8"), "problem reports: both are written where the game reads them: " + text);
    }

    // ---- UI sounds from the ROM: the game folder's stand-in exe cannot make them, so none, and a stamp stops retries
    if (haveRom)
    {
        Check(UiSoundsArt.Ensure(Path.Combine(root, "data"), game, rom!) is null, "no UI sounds from a stand-in exe");
        Check(File.Exists(Path.Combine(UiSoundsArt.Folder(Path.Combine(root, "data")), ".failed")), "a failed attempt is stamped");
    }
    if (exe is not null && File.Exists(exe) && haveRom)
    {
        var sfxData = Path.Combine(root, "sfx-data");
        var sounds = UiSoundsArt.Ensure(sfxData, Path.GetDirectoryName(Path.GetFullPath(exe))!, rom!);
        Check(sounds is not null, "UI sounds made from the ROM");
        foreach (var file in new[] { sounds!.Move!, sounds.Accept!, sounds.Back! })
        {
            var wav = File.ReadAllBytes(file);
            Check(wav.Length > 44 + 4 * 2000 && System.Text.Encoding.ASCII.GetString(wav, 0, 4) == "RIFF" && BitConverter.ToInt32(wav, 24) == 44100
                  && BitConverter.ToInt16(wav, 22) == 2 && BitConverter.ToInt16(wav, 34) == 16, "a 16-bit stereo 44.1 kHz WAV: " + Path.GetFileName(file));
        }
        Check(UiSoundsArt.Ensure(sfxData, game, rom!) is not null, "made once: found again without running the game");
    }
    else skipped.Add("UI sounds from the ROM (set BOF_EXE and BOF_ROM)");

    MusicPackImporter.Remove(adapter, profile);
    Check(!Directory.Exists(music), "remove deletes the music folder");

    // ---- controllers: written into config.ini [GamepadMap]
    var configuration = adapter.ImportExisting(profile)!;
    Check(configuration.DefaultProfile.BindingsFor("snes.a")[0].Control == PhysicalControl.East, "pad map read from config.ini (B is SNES A)");
    adapter.ExportToRuntime(profile, configuration);
    ini = File.ReadAllText(Path.Combine(game, "config.ini"));
    Check(ini.Contains("[Controller]") && ini.Contains("DeadzoneP1") && ini.Contains("WindowScale = 4"), "controller export keeps the rest of config.ini");
    Check(configuration.DefaultProfile.BindingsFor("bof.rotate")[0].Control == PhysicalControl.RightStickPress
        && configuration.DefaultProfile.BindingsFor("bof.rotate_back")[0].Control == PhysicalControl.LeftStickPress, "party rotate defaults to R3 / L3");
    ini = ini.Replace(" = ", "=");
    Check(ini.Contains("Action2Pad=9") && ini.Contains("Action3Pad=8"), "party rotate pads written as host codes (R3 = 9, L3 = 8)");
    configuration.DefaultProfile.Bindings["bof.rotate"] = new() { new PadBinding(PhysicalControl.RightTrigger).ToString() };
    configuration.DefaultProfile.Bindings["bof.rotate_back"] = new();
    adapter.ExportToRuntime(profile, configuration);
    ini = File.ReadAllText(Path.Combine(game, "config.ini")).Replace(" = ", "=");
    Check(ini.Contains("Action2Pad=111") && ini.Contains("Action3Pad=-1"), "a trigger and a cleared row written (R2 = 111, cleared = -1)");
    configuration = adapter.ImportExisting(profile)!;
    Check(configuration.DefaultProfile.BindingsFor("bof.rotate")[0].Control == PhysicalControl.RightTrigger && configuration.DefaultProfile.BindingsFor("bof.rotate_back").Count == 0, "party rotate pads read back");

    // ---- controller shortcuts: the default pairs stay the host's own; any other button goes to [GamepadMap]
    string Line(string key)   // [KeyMap] has the same names for the keyboard
    {
        var document = IniDocument.FromBytes(File.ReadAllBytes(Path.Combine(game, "config.ini")));
        return (document.Get("GamepadMap", key) ?? document.Get("Controller", key)) is { } value ? key + "=" + value.Replace(" ", "") : "";
    }
    string Bound(string id) => string.Join(",", configuration.DefaultProfile.BindingsFor(id));
    void Bind(string id, PadBinding? pad) => configuration.DefaultProfile.Bindings[id] = pad is null ? new() : new() { pad.ToString() };
    void Save() { adapter.ExportToRuntime(profile, configuration); configuration = adapter.ImportExisting(profile)!; }
    var selectL = new PadBinding(PhysicalControl.LeftShoulder, PhysicalControl.Back);
    var selectR3 = new PadBinding(PhysicalControl.RightStickPress, PhysicalControl.Back);
    Check(Bound("bof.pad.settings") == selectL.ToString() && Bound("bof.pad.rewind") == selectR3.ToString() && Bound("bof.pad.turbo") == "" && Bound("bof.pad.states") == new PadBinding(PhysicalControl.RightShoulder, PhysicalControl.Back).ToString(), "shortcut defaults: Select+L, Select+R3, Select+R");
    Check(Line("SettingsGesture") == "SettingsGesture=Select+L" && Line("RewindGesture") == "RewindGesture=Select+R3" && Line("SettingsMenu") == "" && Line("Rewind") == "" && Line("SaveStateMenuPad") == "SaveStateMenuPad=2040" && Line("SaveStateMenu") == "", "default shortcuts stay the game's own pairs");
    Bind("bof.pad.turbo", new(PhysicalControl.RightTrigger));
    Bind("bof.pad.rewind", new(PhysicalControl.LeftTrigger));
    Bind("bof.pad.settings", new(PhysicalControl.Start, PhysicalControl.Back));
    Bind("bof.pad.states", new(PhysicalControl.North, PhysicalControl.Back));
    Bind("bof.pad.fieldguide", new(PhysicalControl.RightStickPress));
    Save();
    Check(Line("Turbo") == "Turbo=R2" && Line("Rewind") == "Rewind=L2" && Line("SettingsMenu") == "SettingsMenu=Back+Start" && Line("SaveStateMenu") == "SaveStateMenu=Back+Y" && Line("Action1Pad") == "Action1Pad=9", "shortcuts written for the game");
    Check(Line("SettingsGesture") == "SettingsGesture=none" && Line("RewindGesture") == "RewindGesture=none" && Line("SaveStateMenuPad") == "SaveStateMenuPad=-1", "a changed shortcut switches the old pair off");
    Check(Bound("bof.pad.turbo") == new PadBinding(PhysicalControl.RightTrigger).ToString() && Bound("bof.pad.settings") == new PadBinding(PhysicalControl.Start, PhysicalControl.Back).ToString()
        && Bound("bof.pad.fieldguide") == new PadBinding(PhysicalControl.RightStickPress).ToString(), "shortcuts read back");
    // Save and load a state: slot 1 is the first name on the game's line, and slots set by hand stay
    Check(Bound("bof.pad.save") == "" && Bound("bof.pad.load") == "" && Line("Save") == "" && Line("Load") == "", "saving and loading a state have no button until one is picked");
    Bind("bof.pad.save", new(PhysicalControl.North, PhysicalControl.RightTrigger)); Bind("bof.pad.load", new(PhysicalControl.LeftStickPress));
    Save();
    Check(Line("Save") == "Save=R2+Y" && Line("Load") == "Load=L3" && Bound("bof.pad.save") == new PadBinding(PhysicalControl.North, PhysicalControl.RightTrigger).ToString() && Bound("bof.pad.load") == new PadBinding(PhysicalControl.LeftStickPress).ToString(), "save and load state buttons written and read back");
    var byHand = File.ReadAllText(Path.Combine(game, "config.ini"));
    File.WriteAllText(Path.Combine(game, "config.ini"), System.Text.RegularExpressions.Regex.Replace(byHand, @"(?m)^Load\s*=\s*L3", "Load = L3, Back+B"));
    configuration = adapter.ImportExisting(profile)!;
    Check(Bound("bof.pad.load") == new PadBinding(PhysicalControl.LeftStickPress).ToString(), "a line with more slots still reads as slot 1");
    Bind("bof.pad.save", null); Bind("bof.pad.load", null);
    Save();
    Check(Line("Save") == "" && Line("Load") == "Load=,Back+B" && Bound("bof.pad.load") == "", "clearing slot 1 keeps a slot 2 set by hand");
    Bind("bof.pad.turbo", new(PhysicalControl.LeftPaddle1));
    var refused = false;
    try { adapter.ExportToRuntime(profile, configuration); } catch (InvalidOperationException) { refused = true; }
    Check(refused && Line("Turbo") == "Turbo=R2", "a button the game cannot read is refused and nothing is written");
    configuration = adapter.ImportExisting(profile)!;
    {
        // The game's own Controls page changed them: the Controllers page's copy follows, and only then.
        string padFile = Path.Combine(game, "config.ini"), ownPath = adapter.ControllerConfigurationPath(profile), before = File.ReadAllText(padFile);
        var ownStore = new ControllerConfigurationStore(ownPath);
        Directory.CreateDirectory(Path.GetDirectoryName(ownPath)!);
        ownStore.Write(configuration, ownStore.Read().Revision);
        string Mine(string id) => string.Join(",", ownStore.Read().Configuration!.DefaultProfile.BindingsFor(id));
        string a = Mine("snes.a"), b = Mine("snes.b"), own = File.ReadAllText(ownPath);
        File.SetLastWriteTimeUtc(padFile, DateTime.UtcNow.AddMinutes(1));
        adapter.ReadSettings(profile);
        Check(File.ReadAllText(ownPath) == own, "the same buttons: the Controllers page's copy is left alone");
        var changed = System.Text.RegularExpressions.Regex.Replace(before, @"(?m)^Controls\s*=.*?(\r?)$", "Controls = DpadUp, DpadDown, DpadLeft, DpadRight, Back, Start, A, B, Y, X, Lb, Rb$1");
        changed = System.Text.RegularExpressions.Regex.Replace(changed, @"(?m)^Turbo\s*=\s*R2", "Turbo = L2+Y");
        File.WriteAllText(padFile, System.Text.RegularExpressions.Regex.Replace(changed, @"(?m)^Action1Pad\s*=.*?(\r?)$", "Action1Pad = -1$1"));
        File.SetLastWriteTimeUtc(padFile, DateTime.UtcNow.AddMinutes(-9)); File.SetLastWriteTimeUtc(ownPath, DateTime.UtcNow.AddMinutes(-5));
        adapter.ReadSettings(profile);
        Check(Mine("snes.a") == a, "an older config.ini changes nothing");
        File.SetLastWriteTimeUtc(padFile, DateTime.UtcNow);
        adapter.ReadSettings(profile);
        Check(Mine("snes.a") == b && Mine("snes.b") == a && Mine("bof.pad.turbo") == new PadBinding(PhysicalControl.North, PhysicalControl.LeftTrigger).ToString() && Mine("bof.pad.fieldguide") == "", "buttons changed in the game show in the Companion");
        File.Delete(ownPath);
        File.WriteAllText(padFile, before);
        Bind("bof.pad.turbo", new(PhysicalControl.LeftPaddle1));
    }
    // ---- back buttons of an Android handheld: one shortcut each, in keys the game's Android screen reads
    string Rear(string key) => IniDocument.FromBytes(File.ReadAllBytes(Path.Combine(game, "config.ini"))).Get("Controller", "ExtraButton" + key) ?? "";
    bool RearRefused() { try { adapter.ExportToRuntime(profile, configuration); return false; } catch (InvalidOperationException) { return true; } }
    adapter.ReadsBackButtons = true;
    Bind("bof.pad.settings", new(PhysicalControl.RightPaddle1));
    Save();
    Check(Rear("C") == "Turbo" && Rear("Z") == "SettingsMenu" && Line("Turbo") == "" && Line("SettingsMenu") == "" && Line("SettingsGesture") == "SettingsGesture=none" && Line("Rewind") == "Rewind=L2", "back buttons written for the Android game");
    Check(Bound("bof.pad.turbo") == new PadBinding(PhysicalControl.LeftPaddle1).ToString() && Bound("bof.pad.settings") == new PadBinding(PhysicalControl.RightPaddle1).ToString(), "back buttons read back");
    Bind("bof.pad.turbo", null); Bind("bof.pad.settings", null); Bind("bof.pad.save", new(PhysicalControl.LeftPaddle1)); Bind("bof.pad.load", new(PhysicalControl.RightPaddle1));
    Save();
    Check(Rear("C") == "Save" && Rear("Z") == "Load" && Bound("bof.pad.save") == new PadBinding(PhysicalControl.LeftPaddle1).ToString() && Bound("bof.pad.load") == new PadBinding(PhysicalControl.RightPaddle1).ToString(), "back buttons can save and load a state");
    Bind("bof.pad.save", null); Bind("bof.pad.load", null); Bind("bof.pad.turbo", new(PhysicalControl.LeftPaddle1)); Bind("bof.pad.settings", new(PhysicalControl.RightPaddle1));
    Save();
    Bind("bof.pad.turbo", new(PhysicalControl.LeftPaddle1, PhysicalControl.Back)); var pair = RearRefused();
    Bind("bof.pad.turbo", new(PhysicalControl.LeftPaddle2)); var lower = RearRefused();
    Bind("bof.pad.turbo", null); Bind("bof.pad.fieldguide", new(PhysicalControl.LeftPaddle1)); var guide = RearRefused();
    Bind("bof.pad.fieldguide", null); var attack = configuration.DefaultProfile.BindingsFor("snes.a").First(); Bind("snes.a", new(PhysicalControl.LeftPaddle1)); var snes = RearRefused();
    Bind("snes.a", attack);
    Check(pair && lower && guide && snes && Rear("C") == "Turbo", "a back button is refused where the game would ignore it");
    adapter.ReadsBackButtons = false;
    foreach (var id in new[] { "bof.pad.turbo", "bof.pad.rewind", "bof.pad.settings", "bof.pad.states", "bof.pad.fieldguide" }) Bind(id, null);
    Save();
    Check(Line("Turbo") == "" && Line("Rewind") == "" && Line("RewindGesture") == "RewindGesture=none" && Line("Action1Pad") == "Action1Pad=0" && Bound("bof.pad.rewind") == "" && Bound("bof.pad.states") == "" && Line("SaveStateMenuPad") == "SaveStateMenuPad=-1", "cleared shortcuts stay cleared");
    Bind("bof.pad.settings", selectL); Bind("bof.pad.rewind", selectR3);
    Bind("snes.l", new(PhysicalControl.LeftTrigger));
    Save();
    Check(Line("SettingsMenu") is "SettingsMenu=Back+Lb" or "SettingsMenu=Back+L1", "Select+L follows the button on the pad when SNES L is moved");
    Bind("snes.l", new(PhysicalControl.LeftShoulder));
    Save();
    Check(Line("SettingsMenu") == "" && Line("SettingsGesture") == "SettingsGesture=Select+L", "back to the game's own pair");

    // ---- live controllers: the Controllers page reads pads through SDL3.dll in the game folder (CMakeLists.txt builds
    // it from the game's own static SDL3). Before it shipped, no controller of any kind was listed there. A virtual pad
    // with the ROG Ally's USB ID is plugged in AFTER the backend started (hot-plug), seen, then unplugged.
    var sdlDll = exe is null ? null : Path.Combine(Path.GetDirectoryName(Path.GetFullPath(exe))!, "SDL3.dll");
    if (sdlDll is not null && File.Exists(sdlDll))
    {
        using var pads = new Sdl3ControllerBackend(new[] { Path.GetDirectoryName(sdlDll)! });
        Check(pads.Available, "SDL3.dll beside the game loads as the launcher's controller backend: " + pads.UnavailableReason);
        var before = pads.Poll().Count;
        var sdl = System.Runtime.InteropServices.NativeLibrary.Load(sdlDll);   // the same module the backend loaded
        var name = System.Runtime.InteropServices.Marshal.StringToHGlobalAnsi("ROG Ally (virtual test pad)");
        var desc = System.Runtime.InteropServices.Marshal.AllocHGlobal(136);
        try
        {
            System.Runtime.InteropServices.Marshal.Copy(new byte[136], 0, desc, 136);
            System.Runtime.InteropServices.Marshal.WriteInt32(desc, 0, 136);            // version = sizeof(SDL_VirtualJoystickDesc)
            System.Runtime.InteropServices.Marshal.WriteInt16(desc, 4, 1);              // SDL_JOYSTICK_TYPE_GAMEPAD
            System.Runtime.InteropServices.Marshal.WriteInt16(desc, 8, 0x0B05);         // ASUS
            System.Runtime.InteropServices.Marshal.WriteInt16(desc, 10, 0x1ABE);        // ROG Ally
            System.Runtime.InteropServices.Marshal.WriteInt16(desc, 12, 6);             // axes
            System.Runtime.InteropServices.Marshal.WriteInt16(desc, 14, 15);            // buttons
            System.Runtime.InteropServices.Marshal.WriteIntPtr(desc, 40, name);
            var attach = System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<SdlAttach>(System.Runtime.InteropServices.NativeLibrary.GetExport(sdl, "SDL_AttachVirtualJoystick"));
            var detach = System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<SdlDetach>(System.Runtime.InteropServices.NativeLibrary.GetExport(sdl, "SDL_DetachVirtualJoystick"));
            var press = System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<SdlVirtualButton>(System.Runtime.InteropServices.NativeLibrary.GetExport(sdl, "SDL_SetJoystickVirtualButton"));
            var openJoystick = System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<SdlOpenJoystick>(System.Runtime.InteropServices.NativeLibrary.GetExport(sdl, "SDL_GetJoystickFromID"));
            var id = attach(desc);
            Check(id != 0, "a virtual pad attaches");
            var seen = pads.Poll().FirstOrDefault(d => d.InstanceId == id.ToString());
            Check(seen is not null && pads.Poll().Count == before + 1 && seen.Vendor == 0x0B05 && seen.Product == 0x1ABE, "a pad plugged in after the launcher opened is listed, with its USB ID");
            press(openJoystick(id), 8, true);   // SDL_GAMEPAD_BUTTON_RIGHT_STICK: R3, the party rotate button
            pads.Poll();
            Check(pads.State(id.ToString())?.IsPressed(PhysicalControl.RightStickPress) == true, "its R3 press reaches the Controllers page");
            Check(detach(id) && pads.Poll().All(d => d.InstanceId != id.ToString()), "unplugged, it leaves the list");
        }
        finally { System.Runtime.InteropServices.Marshal.FreeHGlobal(desc); System.Runtime.InteropServices.Marshal.FreeHGlobal(name); }
    }
    else skipped.Add("live controllers through SDL3.dll (set BOF_EXE to a built game with SDL3.dll beside it)");

    // ---- saves
    Check(adapter.SaveSources(profile).Single() == Path.Combine(game, "saves"), "saves\\ (with each translation's saves\\<code>\\)");

    // ---- jukebox (launcher 0.13.0): the game's own --jukebox stdin mode, played through the pipe
    var jukebox = (IJukeboxGame)adapter;
    Check(jukebox.JukeboxTracks.Count == MusicTracks.All.Count && jukebox.JukeboxTracks.All(t => t.Number is >= 16 and <= 68), "jukebox offers the game's songs 16-68");
    Check(jukebox.JukeboxProcess(profile) is null == (jukebox.JukeboxUnavailableReason(profile) is not null), "jukebox: a process exactly when there is no reason not to");
    if (!haveRom) Check(jukebox.JukeboxProcess(profile) is null && jukebox.JukeboxUnavailableReason(profile)!.Contains("ROM"), "jukebox waits for the ROM");
    if (exe is not null && haveRom)
    {
        var start = jukebox.JukeboxProcess(profile);
        Check(start is not null && start.ArgumentList.Contains("--jukebox") && start.Environment["SDL_AUDIODRIVER"] == "dummy", "jukebox process once the ROM checks out");
        (int Code, byte[] Pcm, List<string> Err) Run(IEnumerable<string> args, string input, Func<List<string>, bool>? quitWhen = null)
        {
            var info = new ProcessStartInfo(exe) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true };
            foreach (var arg in args) info.ArgumentList.Add(arg);
            info.Environment["SDL_VIDEODRIVER"] = "dummy"; info.Environment["SDL_AUDIODRIVER"] = "dummy";
            using var process = Process.Start(info)!;
            var err = new List<string>();
            process.ErrorDataReceived += (_, e) => { if (e.Data is not null) lock (err) err.Add(e.Data); };
            process.BeginErrorReadLine();
            var pcm = new MemoryStream();
            var reader = Task.Run(() => process.StandardOutput.BaseStream.CopyTo(pcm));
            process.StandardInput.Write(input); process.StandardInput.Flush();
            var until = DateTime.UtcNow.AddSeconds(120);
            while (!process.HasExited && DateTime.UtcNow < until)
            {
                lock (err) if (quitWhen?.Invoke(err) == true) { try { process.StandardInput.WriteLine("quit"); process.StandardInput.Close(); } catch (IOException) { } quitWhen = null; }
                Thread.Sleep(20);
            }
            if (!process.WaitForExit(10_000)) { process.Kill(true); throw new Exception("FAIL: jukebox process did not end"); }
            reader.Wait(10_000);
            process.WaitForExit();
            lock (err) return (process.ExitCode, pcm.ToArray(), err.ToList());
        }
        static bool Loud(byte[] pcm) { for (var i = 0; i + 1 < pcm.Length; i += 2) if (Math.Abs(BitConverter.ToInt16(pcm, i)) > 256) return true; return false; }

        var jingle = Run(new[] { "--jukebox", "--rom", rom! }, "rate 48000\nplay 30\n");
        Check(jingle.Code == 0 && jingle.Err.Contains("{\"ended\":30}") && jingle.Pcm.Length % 4 == 0 && Loud(jingle.Pcm), "jukebox: a jingle plays, sends ended, exits 0");
        var song = Run(new[] { "--jukebox", "--rom", rom! }, "rate 32000\nplay 16\n", err => err.Contains("{\"loop\":16,\"n\":1}"));
        Check(song.Code == 0 && song.Err.Contains("{\"loop\":16,\"n\":1}") && Loud(song.Pcm) && song.Pcm.Length > 4 * 32000 * 10, "jukebox: a song loops (loop event), quit ends it with 0");
        var missing = Run(new[] { "--jukebox", "--rom", Path.Combine(root, "no-such.sfc") }, "rate 32000\nplay 16\n");
        Check(missing.Code == 2 && missing.Err.LastOrDefault()?.Contains("No ROM") == true, "jukebox refuses without a ROM: exit 2, reason last");
        var other = Path.Combine(root, "other.sfc"); File.WriteAllBytes(other, new byte[RomCheck.Size]);
        var wrong = Run(new[] { "--jukebox", "--rom", other }, "rate 32000\nplay 16\n");
        Check(wrong.Code == 2 && wrong.Err.LastOrDefault()?.Contains("not the Breath of Fire (USA) ROM") == true, "jukebox refuses another ROM: exit 2, reason last");
    }
    else skipped.Add("jukebox pipe (set BOF_EXE and BOF_ROM)");

    Check(adapter.UpdateSource.AssetNameFor("android-arm64", Companion.Launcher.Updates.SemanticVersion.Parse("0.3.37")) == "breathoffire-0.3.37-android-arm64.apk", "Android updates name the published .apk");
    // ---- updates (launcher 0.13.0): player files the package did not ship follow the player, with no hook of ours
    {
        var parent = Path.Combine(root, "Games", "Breath of Fire");
        var old = Path.Combine(parent, "v0.2.2");
        Directory.CreateDirectory(Path.Combine(old, "diagnostics"));
        Directory.CreateDirectory(Path.Combine(old, "saves"));
        File.WriteAllText(Path.Combine(old, "diagnostics", "on.txt"), "on\n");
        File.WriteAllText(Path.Combine(old, "config.ini"), "[Graphics]\nWindowScale = 4\n");
        File.WriteAllText(Path.Combine(old, "text_speed.txt"), "instant\n");
        File.WriteAllBytes(Path.Combine(old, "saves", "bof.srm"), new byte[] { 1, 2, 3 });
        File.WriteAllText(Path.Combine(old, "config.default.ini"), "old default\n");
        File.WriteAllText(Path.Combine(old, "old-only.dll"), "old program file");
        File.WriteAllText(Path.Combine(old, "Breath of Fire Companion.exe"), "old launcher");
        File.WriteAllText(Path.Combine(old, GameProcess.ExeName), "old game");
        var zip = Path.Combine(root, "breathoffire-0.3.0-windows-x64.zip");
        using (var archive = System.IO.Compression.ZipFile.Open(zip, System.IO.Compression.ZipArchiveMode.Create))
            foreach (var (name, text) in new[] { ("Breath of Fire Companion.exe", "new launcher"), (GameProcess.ExeName, "new game"), ("config.default.ini", "new default\n"), ("SDL3.dll", "new library") })
                using (var writer = new StreamWriter(archive.CreateEntry("breathoffire-0.3.0/" + name).Open())) writer.Write(text);
        var release = new Companion.Launcher.Updates.UpdateRelease(Companion.Launcher.Updates.SemanticVersion.Parse("0.3.0"), "v0.3.0", "0.3.0", "",
            new Companion.Launcher.Updates.UpdateAsset(Path.GetFileName(zip), new Uri(zip), new FileInfo(zip).Length, null), null, null, false);
        var work = Path.Combine(parent, ".companion-update-test");
        Directory.CreateDirectory(work);
        var result = Companion.Launcher.Updates.UpdateInstaller.Install(new InstallAt(adapter, old, "0.2.2", Path.Combine(root, "data", "upd")), release, zip, work,
            new Companion.Launcher.Updates.UpdateInstallOptions { ShortcutDirectories = Array.Empty<string>() });
        var next = result.NewDirectory;
        Check(Path.GetFileName(next) == "v0.3.0" && Directory.Exists(old), "update installs beside the old version (kept for rollback)");
        Check(File.ReadAllText(Path.Combine(next, "diagnostics", "on.txt")) == "on\n", "update carries diagnostics\\on.txt");
        Check(File.Exists(Path.Combine(next, "config.ini")) && File.Exists(Path.Combine(next, "text_speed.txt")) && File.ReadAllBytes(Path.Combine(next, "saves", "bof.srm")).Length == 3,
            "update carries config.ini, option files and saves\\");
        Check(File.ReadAllText(Path.Combine(next, "config.default.ini")) == "new default\n" && File.ReadAllText(Path.Combine(next, GameProcess.ExeName)) == "new game", "files the release ships stay as shipped");
        Check(File.ReadAllText(Path.Combine(next, "SDL3.dll")) == "new library", "a file new in the release (SDL3.dll, from 0.3.4) reaches an install that never had it");
        Check(!File.Exists(Path.Combine(next, "old-only.dll")), "a hand-unzipped install's program files stay behind");
    }

    Console.WriteLine(JsonSerializer.Serialize(new { passed = true, checks, skipped }));
    return 0;
}
finally
{
    try { Directory.Delete(root, true); } catch (IOException) { }
}
/// <summary>The adapter's own update hooks, installed from a test folder instead of the running launcher's.</summary>
sealed class InstallAt(Companion.Launcher.Updates.IUpdatableGame game, string install, string version, string data) : Companion.Launcher.Updates.IUpdatableGame
{
    public Companion.Launcher.Updates.UpdateSource UpdateSource => game.UpdateSource;
    public string UpdateDataDirectory => data;
    public string? CurrentVersion => version;
    public string InstallDirectory => install;
    public void MigrateInstall(Companion.Launcher.Updates.UpdateMigrationContext context) => game.MigrateInstall(context);
    public bool CarryPlayerFiles => game.CarryPlayerFiles;
}
[System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] delegate uint SdlAttach(IntPtr desc);
[System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] [return: System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.U1)] delegate bool SdlDetach(uint id);
[System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] [return: System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.U1)] delegate bool SdlVirtualButton(IntPtr joystick, int button, [System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.U1)] bool down);
[System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] delegate IntPtr SdlOpenJoystick(uint id);
