using System.Globalization;
using System.Text.Json;
using Companion.Launcher.Core;
using Companion.Launcher.Input;



/// <summary>
/// The shortcuts on the Controllers page: fast-forward, rewind, the in-game settings, the save-state menu, saving and
/// loading a state, and the Field Guide, each on one button or on two held together.
/// The host reads them from config.ini in two places. [GamepadMap] takes any command on any pad button or pair (snesrecomp
/// config.c, ParseGamepadArray). Settings and rewind also have a built-in pair of SNES buttons, [Controller]
/// SettingsGesture and RewindGesture (the save-state menu has one of pad buttons, SaveStateMenuPad); it stays in charge while the default is kept, and is "none" once the player picks
/// something else, so the old pair stops working.
/// </summary>
public sealed partial class GameAdapter
{
    private sealed record PadShortcut(string Id, string Label, string Command, PadBinding? Default = null, string? Gesture = null, string? GestureDefault = null);

    /// <summary>In a class of its own: GameAdapter.cs builds its action list from it, and field order across partial files is not fixed.</summary>
    private static class PadShortcuts
    {
        internal static readonly PadShortcut[] All =
        {
            new("bof.pad.turbo", "Fast-forward (hold)", "Turbo"),
            new("bof.pad.rewind", "Rewind", "Rewind", new(PhysicalControl.RightStickPress, PhysicalControl.Back), "RewindGesture", "Select+R3"),
            new("bof.pad.settings", "In-game settings", "SettingsMenu", new(PhysicalControl.LeftShoulder, PhysicalControl.Back), "SettingsGesture", "Select+L"),
            new("bof.pad.states", "Save-state menu", "SaveStateMenu", new(PhysicalControl.RightShoulder, PhysicalControl.Back)),
            // The host's own quick keys (Shift+F1 and F1): the first name on the line is slot 1. No default: a load drops what came after the save.
            new("bof.pad.save", "Save state (slot 1)", "Save"),
            new("bof.pad.load", "Load state (slot 1)", "Load"),
        };
    }
    private static PadShortcut[] Shortcuts => PadShortcuts.All;
    /// <summary>[Controller] SaveStateMenuPad: Select+R as the host's button-pair code (1000 + a bit per SDL button; src/main.c), or -1 for none.</summary>
    private const string StatesKey = "SaveStateMenuPad", StatesDefault = "2040", StatesOff = "-1";
    private const string FieldGuidePad = "bof.pad.fieldguide", FieldGuideKey = "Action1Pad";

    /// <summary>A handheld's back buttons, Android only (C and Z; which side each is on differs between handhelds): SDL has no name for them, so the game's Android screen reads them
    /// itself (GameActivity.java, src/bof_touch.c). config.ini [Controller] holds one command for each.</summary>
    private const string BackSection = "Controller";
    private static readonly (PhysicalControl Control, string Key)[] BackButtons = { (PhysicalControl.LeftPaddle1, "ExtraButtonC"), (PhysicalControl.RightPaddle1, "ExtraButtonZ") };
    private static bool IsRear(PhysicalControl? control) => control is PhysicalControl.LeftPaddle1 or PhysicalControl.RightPaddle1 or PhysicalControl.LeftPaddle2 or PhysicalControl.RightPaddle2;
    /// <summary>Whether this system's game can use back buttons. Settable for the tests, which run on a computer.</summary>
    internal bool ReadsBackButtons { get; set; } = HostPlatform.Mobile;

    /// <summary>Refuses a back button where the game would ignore it, before anything is written.</summary>
    private void CheckBackButtons(ControllerProfile profile)
    {
        foreach (var action in Actions)
            foreach (var binding in profile.BindingsFor(action.Id).Where(b => IsRear(b.Control) || IsRear(b.Modifier)))
                if (!ReadsBackButtons || binding.Modifier is not null || BackButtons.All(b => b.Control != binding.Control) || Shortcuts.All(s => s.Id != action.Id))
                    throw new InvalidOperationException(ReadsBackButtons
                        ? $"{action.Label} cannot use that extra button. Extra and back buttons work on their own, for any shortcut here except the Field Guide."
                        : $"{action.Label} cannot use {PhysicalControls.PositionName(IsRear(binding.Control) ? binding.Control : binding.Modifier!.Value)}. Pick another button.");
    }

    private static IEnumerable<InputActionDefinition> ShortcutActions => Shortcuts
        .Select(s => new InputActionDefinition(s.Id, s.Label, "Shortcuts", s.Default is { } pad ? new[] { pad } : Array.Empty<PadBinding>(), AllowChord: true, MaximumBindings: 1))
        .Append(new(FieldGuidePad, "Field Guide", "Shortcuts", Array.Empty<PadBinding>(), MaximumBindings: 1));

    /// <summary>The built-in pair is one of SNES buttons, so it only equals the default pad buttons while those two are not remapped.</summary>
    private static bool GestureFits(PadShortcut shortcut, ControllerProfile profile) =>
        profile.BindingsFor("snes.select").FirstOrDefault() == new PadBinding(PhysicalControl.Back)
        && (shortcut.Command != "SettingsMenu" || profile.BindingsFor("snes.l").FirstOrDefault() == new PadBinding(PhysicalControl.LeftShoulder));

    /// <summary>The Controllers page keeps its own copy of the buttons (controllers.json). When they were changed on the game's own Controls page
    /// since (src/bof_controls.c), that copy takes them over, or the page would show the old ones and put them back on the next Save.</summary>
    private void FollowTheGame(ProfileDescriptor profile, string data)
    {
        try
        {
            string ini = Path.Combine(data, NativeConfig.ConfigFile), own = ControllerConfigurationPath(profile);
            if (!Usable(data) || !File.Exists(own) || File.GetLastWriteTimeUtc(ini) <= File.GetLastWriteTimeUtc(own)) return;
            var store = new ControllerConfigurationStore(own);
            var (mine, revision) = store.Read();
            if (mine is null || ImportExisting(profile) is not { } game) return;
            var changed = Actions.Where(action => !mine.DefaultProfile.BindingsFor(action.Id).SequenceEqual(game.DefaultProfile.BindingsFor(action.Id))).ToArray();
            if (changed.Length == 0) return;
            foreach (var action in changed) mine.DefaultProfile.Bindings[action.Id] = game.DefaultProfile.BindingsFor(action.Id).Select(binding => binding.ToString()).ToList();
            store.Write(mine, revision);
        }
        // The copy stays as it is: a damaged one is the Controllers page's to explain.
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException or JsonException or SettingsConflictException) { }
    }

    /// <summary>A [GamepadMap] line's first entry, and the rest with its comma.</summary>
    private static (string First, string Others) FirstOf(IniDocument document, string command)
    {
        var line = StripComment(document.Get("GamepadMap", command) ?? "");
        var comma = line.IndexOf(',');
        return comma < 0 ? (line, "") : (line[..comma].Trim(), line[comma..].Trim(',', ' ').Length == 0 ? "" : line[comma..]);
    }

    private static void ReadShortcuts(IniDocument document, ControllerProfile profile)
    {
        foreach (var shortcut in Shortcuts)
        {
            PadBinding? binding = null;
            var mapped = FirstOf(document, shortcut.Command).First;
            if (mapped.Length > 0 && !mapped.Equals("None", StringComparison.OrdinalIgnoreCase)) binding = SnesRecompGamepadMap.ParseBinding(mapped);
            else if (shortcut.Gesture is not null) binding = ReadGesture(StripComment(document.Get("Controller", shortcut.Gesture) ?? ""), shortcut, profile);
            else if (shortcut.Command == "SaveStateMenu" && StripComment(document.Get("Controller", StatesKey) ?? "") != StatesOff) binding = shortcut.Default;
            foreach (var (rear, key) in BackButtons)
                if (StripComment(document.Get(BackSection, key) ?? "").Equals(shortcut.Command, StringComparison.OrdinalIgnoreCase)) binding = new(rear);
            profile.Bindings[shortcut.Id] = binding is null ? new() : new() { binding.ToString() };
        }
        var code = int.TryParse(StripComment(document.Get("Controller", FieldGuideKey) ?? ""), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var value) ? value : 0;
        profile.Bindings[FieldGuidePad] = ControlOf(code) is { } control ? new() { new PadBinding(control).ToString() } : new();
    }

    private static PadBinding? ReadGesture(string text, PadShortcut shortcut, ControllerProfile profile)
    {
        if (text.Equals("none", StringComparison.OrdinalIgnoreCase)) return null;
        PhysicalControl? Pad(string name) => name.ToLowerInvariant() switch
        {
            "l3" => PhysicalControl.LeftStickPress, "r3" => PhysicalControl.RightStickPress,
            var snes => profile.BindingsFor("snes." + (snes == "back" ? "select" : snes)).FirstOrDefault()?.Control,
        };
        var names = (text.Length == 0 ? shortcut.GestureDefault! : text).Split('+', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
        return names.Length == 2 && Pad(names[0]) is { } held && Pad(names[1]) is { } pressed ? new(pressed, held) : shortcut.Default;
    }

    private static void WriteShortcuts(IniDocument document, ControllerProfile profile, bool shoulderAsLb)
    {
        foreach (var (_, key) in BackButtons) document.Remove(BackSection, key);
        foreach (var shortcut in Shortcuts)
        {
            var binding = profile.BindingsFor(shortcut.Id).FirstOrDefault();
            var states = shortcut.Command == "SaveStateMenu";
            var builtIn = shortcut.Default is not null && binding == shortcut.Default && (states || GestureFits(shortcut, profile));
            var rear = binding is null ? null : BackButtons.FirstOrDefault(b => b.Control == binding.Control).Key;
            if (rear is not null) document.Set(BackSection, rear, shortcut.Command);
            else if (binding is not null && !builtIn)
                foreach (var control in new[] { binding.Control, binding.Modifier ?? binding.Control })
                    if (!SnesRecompGamepadMap.Supports(control))
                        throw new InvalidOperationException($"{shortcut.Label} cannot use {PhysicalControls.PositionName(control)}. Pick a face button, the D-pad, a shoulder button, a trigger, a stick click, Select, Start or Guide.");
            // No line at all when it is not used: the host has no word for "no button" and would log it as unknown.
            // Save and Load take a list, one entry a slot; slots 2-4 set by hand stay.
            var others = FirstOf(document, shortcut.Command).Others;
            var written = binding is null || builtIn || rear is not null ? "" : SnesRecompGamepadMap.Format(binding, shoulderAsLb);
            if (written.Length + others.Length == 0) document.Remove("GamepadMap", shortcut.Command);
            else document.Set("GamepadMap", shortcut.Command, written + others);
            if (shortcut.Gesture is not null) document.Set("Controller", shortcut.Gesture, builtIn ? shortcut.GestureDefault! : "none");
            if (states) document.Set("Controller", StatesKey, builtIn ? StatesDefault : StatesOff);
        }
        // One control, as a pad code; 0 is "no button".
        var guide = profile.BindingsFor(FieldGuidePad).FirstOrDefault();
        document.Set("Controller", FieldGuideKey, (guide is null ? 0 : PadCode(guide.Control)).ToString(CultureInfo.InvariantCulture));
    }
}
