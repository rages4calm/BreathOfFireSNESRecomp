using System.Text.Json;
using Companion.Launcher.Core;

/// <summary>The GBA battle UI's settings (NativeConfig.GbaRomId, NativeConfig.BattleUiId, NativeConfig.PortraitsId, NativeConfig.IconsId): a GBA ROM is saved only when it
/// is the verified USA ROM, and Battle UI, Portraits or Icons = GBA only while one is. The refusals appear beside the option.</summary>
public sealed partial class GameAdapter
{
    private const string GbaCheckTitle = "Check GBA ROM";

    /// <summary>The refusal for a change to the GBA settings, or null. Only changed values are judged, so a GBA ROM that later
    /// went missing never blocks saving anything else (the game then quietly uses the SNES look).</summary>
    internal static string? GbaProblem(IReadOnlyDictionary<string, JsonElement> before, IReadOnlyDictionary<string, JsonElement> after)
    {
        static string Get(IReadOnlyDictionary<string, JsonElement> v, string id) => v.TryGetValue(id, out var e) && e.ValueKind == JsonValueKind.String ? e.GetString() ?? "" : "";
        var rom = Get(after, NativeConfig.GbaRomId).Trim().Trim('"');
        if (rom != Get(before, NativeConfig.GbaRomId).Trim().Trim('"') && rom.Length > 0 && GbaRomCheck.Check(rom) is { Kind: not GbaRomCheck.Kind.Usa } bad)
            return "GBA ROM: " + bad.Message;
        if (Get(after, NativeConfig.BattleUiId) == "gba" && Get(before, NativeConfig.BattleUiId) != "gba" && GbaRomCheck.Check(rom).Kind != GbaRomCheck.Kind.Usa)
            return "Battle UI: GBA needs your own Breath of Fire (USA) GBA ROM. Choose it under GBA ROM first; Check GBA ROM says when it is verified.";
        if (Get(after, NativeConfig.PortraitsId) == "gba" && Get(before, NativeConfig.PortraitsId) != "gba" && GbaRomCheck.Check(rom).Kind != GbaRomCheck.Kind.Usa)
            return "Portraits: GBA needs your own Breath of Fire (USA) GBA ROM. Choose it under GBA ROM first; Check GBA ROM says when it is verified.";
        if (Get(after, NativeConfig.IconsId) == "gba" && Get(before, NativeConfig.IconsId) != "gba" && GbaRomCheck.Check(rom).Kind != GbaRomCheck.Kind.Usa)
            return "Icons: GBA needs your own Breath of Fire (USA) GBA ROM. Choose it under GBA ROM first; Check GBA ROM says when it is verified.";
        return null;
    }

    /// <summary>One line for the Play page about the GBA ROM, or null when none is set.</summary>
    internal static string? GbaSummary(IReadOnlyDictionary<string, JsonElement> values)
    {
        var rom = values.TryGetValue(NativeConfig.GbaRomId, out var r) && r.ValueKind == JsonValueKind.String ? r.GetString() ?? "" : "";
        if (rom.Trim().Length == 0) return null;
        var check = GbaRomCheck.Check(rom.Trim().Trim('"'));
        var gba = values.TryGetValue(NativeConfig.BattleUiId, out var u) && u.ValueKind == JsonValueKind.String && u.GetString() == "gba";
        var faces = values.TryGetValue(NativeConfig.PortraitsId, out var f) && f.ValueKind == JsonValueKind.String && f.GetString() == "gba";
        var icons = values.TryGetValue(NativeConfig.IconsId, out var i) && i.ValueKind == JsonValueKind.String && i.GetString() == "gba";
        return check.Kind == GbaRomCheck.Kind.Usa ? (gba || faces || icons ? check.Message + (gba ? " Battles use the GBA panels." : "") + (faces ? " Menus use the GBA portraits." : "") + (icons ? " Lists use the GBA icons." : "") : null)
            : check.Message + (gba || faces || icons ? " The SNES look stays until it is fixed." : "");
    }

    private Task<LauncherToolResult> CheckGbaRomAsync(LauncherToolContext context)
    {
        var rom = Text(context.Values, NativeConfig.GbaRomId) ?? "";
        var check = GbaRomCheck.Check(rom.Trim().Trim('"'));
        return Task.FromResult(check.Kind == GbaRomCheck.Kind.Usa ? LauncherToolResult.Success(check.Message) : LauncherToolResult.Failure(check.Message));
    }
}
