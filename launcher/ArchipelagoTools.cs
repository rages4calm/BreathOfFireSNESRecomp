using System.IO.Compression;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;
using Companion.Launcher.Core;
#if WINDOWS
using Microsoft.Win32;
#endif

/// <summary>
/// The Archipelago page's tools: find Archipelago, install the game's world (bof.apworld) into it, write the player YAML
/// for generating, and test the room settings against the server the way the game connects (src/bof_ap_net.c).
/// Everything here works without a window; <see cref="GameAdapter"/> adds the dialogs when it has one.
/// </summary>
public static class ArchipelagoTools
{
    public const string GameName = "Breath of Fire";
    public const string WorldFile = "bof.apworld";
    /// <summary>The Archipelago version the game and its world are built for (the game's Connect sends the same).</summary>
    public const string ApVersion = "0.6.8";
    public const string DownloadHint = "Archipelago is free from https://archipelago.gg (its Setup page links the Windows installer).";
    public const string ProgressionId = "ap.progression", KeyItemsId = "ap.keyitems";
    public static readonly TimeSpan ConnectTimeout = TimeSpan.FromSeconds(10);

    public sealed record Outcome(bool Ok, string Message);

    /// <summary>Launcher-only: kept in the launcher's settings.json and used only for the player YAML.</summary>
    public static OptionDefinition KeyItemsOption => new(KeyItemsId, "Archipelago", "Key items", OptionKind.Choice, OptionValue.From("shuffled"),
        "For the player YAML only. Shuffled puts the key items that open the way (Tablet, Fife, Sphere, Pass, the Dragon gear and more) into the room, and their own chests become checks; the room's logic follows the story, so every seed can be finished. Vanilla leaves them where the game put them.",
        Choices: new[] { new ChoiceItem("shuffled", "Shuffled"), new ChoiceItem("vanilla", "Vanilla") });

    /// <summary>Launcher-only: kept in the launcher's settings.json and used only for the player YAML.</summary>
    public static OptionDefinition ProgressionOption => new(ProgressionId, "Archipelago", "Other games' progression items in Breath of Fire", OptionKind.Choice, OptionValue.From("on"),
        "For the player YAML only. On lets the room put other players' progression items in Breath of Fire's chests; the room's logic knows how far into the story each chest is. Off keeps those to useful items and filler. Places that close for good never hold one either way.",
        Choices: new[] { new ChoiceItem("on", "On"), new ChoiceItem("off", "Off") });

    // ---------------------------------------------------------------- finding Archipelago

    /// <summary>A folder counts as an Archipelago install when it holds its launcher, its generator or a custom_worlds folder.</summary>
    public static bool IsArchipelagoFolder(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder) || !Path.IsPathFullyQualified(folder) || !Directory.Exists(folder)) return false;
        return File.Exists(Path.Combine(folder, "ArchipelagoLauncher.exe")) || File.Exists(Path.Combine(folder, "ArchipelagoGenerate.exe"))
            || Directory.Exists(Path.Combine(folder, "custom_worlds"));
    }

    /// <summary>The first candidate that is an Archipelago install, as a full path without a trailing separator.</summary>
    public static string? Find(IEnumerable<string?> candidates)
    {
        foreach (var candidate in candidates)
        {
            if (string.IsNullOrWhiteSpace(candidate)) continue;
            var folder = candidate.Trim().Trim('"');
            try { folder = Path.GetFullPath(folder).TrimEnd('\\', '/'); }
            catch (Exception error) when (error is ArgumentException or NotSupportedException or PathTooLongException) { continue; }
            if (IsArchipelagoFolder(folder)) return folder;
        }
        return null;
    }

    /// <summary>Where Archipelago usually is: the folder the player chose before, the installer's default
    /// (C:\ProgramData\Archipelago), the uninstall entries in the registry, then the per-user app data folders.</summary>
    public static IEnumerable<string?> Candidates(string? remembered)
    {
        yield return remembered;
        yield return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "Archipelago");
        foreach (var location in RegistryInstallLocations()) yield return location;
        yield return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Archipelago");
        yield return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Archipelago");
    }

    private static List<string> RegistryInstallLocations()
    {
        var found = new List<string>();
#if WINDOWS
        foreach (var hive in new[] { RegistryHive.CurrentUser, RegistryHive.LocalMachine })
            foreach (var view in new[] { RegistryView.Registry64, RegistryView.Registry32 })
            {
                try
                {
                    using var root = RegistryKey.OpenBaseKey(hive, view);
                    using var uninstall = root.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall");
                    if (uninstall is null) continue;
                    foreach (var name in uninstall.GetSubKeyNames())
                    {
                        using var entry = uninstall.OpenSubKey(name);
                        if (entry?.GetValue("DisplayName") is string display && display.StartsWith("Archipelago", StringComparison.OrdinalIgnoreCase)
                            && entry.GetValue("InstallLocation") is string location && location.Length > 0)
                            found.Add(location);
                    }
                }
                catch (Exception error) when (error is System.Security.SecurityException or UnauthorizedAccessException or IOException) { }
            }
#endif
        return found;
    }

    // ---------------------------------------------------------------- installing the world

    /// <summary>The world the release ships beside the game.</summary>
    public static string WorldSource(string gameFolder) => Path.Combine(gameFolder, "archipelago", WorldFile);

    /// <summary>The world_version in an .apworld's archipelago.json, or null.</summary>
    public static string? WorldVersion(string apworld)
    {
        try
        {
            using var zip = ZipFile.OpenRead(apworld);
            var manifest = zip.Entries.FirstOrDefault(entry => entry.Name.Equals("archipelago.json", StringComparison.OrdinalIgnoreCase));
            if (manifest is null || manifest.Length > 65536) return null;
            using var stream = manifest.Open();
            using var json = JsonDocument.Parse(stream);
            return json.RootElement.TryGetProperty("world_version", out var version) && version.ValueKind == JsonValueKind.String ? version.GetString() : null;
        }
        catch (Exception error) when (error is IOException or InvalidDataException or JsonException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Copies the game's bof.apworld into <paramref name="apFolder"/>\custom_worlds, replacing an older copy.</summary>
    public static Outcome InstallWorld(string gameFolder, string apFolder)
    {
        var source = WorldSource(gameFolder);
        if (!File.Exists(source))
            return new(false, $"This copy of the game has no {Path.Combine("archipelago", WorldFile)}. Download the full release again: the Archipelago world ships with it.");
        var custom = Path.Combine(apFolder, "custom_worlds");
        var target = Path.Combine(custom, WorldFile);
        var version = WorldVersion(source);
        var named = version is null ? "Breath of Fire" : $"Breath of Fire {version}";
        string message;
        try
        {
            Directory.CreateDirectory(custom);
            if (File.Exists(target) && File.ReadAllBytes(target).AsSpan().SequenceEqual(File.ReadAllBytes(source)))
                message = $"{named} was already installed in Archipelago ({target}). Nothing to change.";
            else
            {
                var old = File.Exists(target) ? WorldVersion(target) : null;
                var replaced = File.Exists(target);
                File.Copy(source, target, overwrite: true);
                message = $"{named} is installed in Archipelago ({target})."
                    + (replaced ? old is not null && old != version ? $" It replaced version {old}." : " It replaced the copy that was there." : "")
                    + " If the Archipelago Launcher is open, close and reopen it so it sees the change.";
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return new(false, $"Could not copy {WorldFile} into {custom}: {error.Message} Close Archipelago if it is running and try again.");
        }
        foreach (var shadow in new[] { Path.Combine(apFolder, "worlds", "bof"), Path.Combine(apFolder, "lib", "worlds", "bof") })
            if (Directory.Exists(shadow))
                message += $" Warning: {shadow} is an unpacked copy of the world, and Archipelago uses it instead of {WorldFile}. Delete that folder so the installed version is the one used.";
        return new(true, message);
    }

    // ---------------------------------------------------------------- the player YAML

    /// <summary>Why <paramref name="slot"/> cannot be an Archipelago player name, or null when it can. Nothing is changed
    /// silently: the game connects with the Slot name row, so the YAML must carry exactly the same name.</summary>
    public static string? SlotProblem(string slot)
    {
        var name = slot.Trim();
        if (name.Length == 0) return "Enter your Slot name first: it becomes your name in the room.";
        if (name.Length > 16) return $"\"{name}\" is {name.Length} characters; Archipelago names are at most 16. Shorten the Slot name.";
        if (name.Any(ch => ch < ' ' || ch == (char)0x7F)) return "The Slot name holds a control character. Type it again.";
        if (name.IndexOfAny(new[] { '{', '}', '%', '?' }) >= 0)
            return "Leave { } % and ? out of the Slot name: Archipelago reads them as placeholders and would rename you.";
        if (name == "Archipelago") return "\"Archipelago\" is reserved by Archipelago. Choose another Slot name.";
        return null;
    }

    /// <summary>The player YAML for generating, in Archipelago's own template conventions: booleans as quoted 'true'/'false'.</summary>
    public static string BuildYaml(string slot, bool keyItemsShuffled, bool progressionInWorld, bool deathLink)
    {
        static string Bool(bool value) => value ? "'true'" : "'false'";
        var name = "'" + slot.Trim().Replace("'", "''") + "'";
        return string.Join("\n",
            "# Breath of Fire player options, saved by Breath of Fire Companion.",
            "# To play: generate a room with this file (Archipelago Launcher, Generate), or send it to whoever generates the room.",
            "name: " + name,
            "description: Breath of Fire player options saved by Breath of Fire Companion",
            "game: " + GameName,
            "requires:",
            "  version: " + ApVersion + " # Version of Archipelago required for this yaml to work as expected.",
            "",
            GameName + ":",
            "  key_items: " + (keyItemsShuffled ? "shuffled" : "vanilla"),
            "  progression_in_world: " + Bool(progressionInWorld),
            "  death_link: " + Bool(deathLink),
            "");
    }

    /// <summary>A file name Windows accepts, as Archipelago makes them (Utils.get_file_safe_name).</summary>
    public static string YamlFileName(string slot) =>
        new string(slot.Trim().Where(ch => ch >= ' ' && "<>:\"/\\|?*".IndexOf(ch) < 0).ToArray()).TrimEnd('.', ' ') is { Length: > 0 } safe ? safe + ".yaml" : "player.yaml";

    /// <summary>True when <paramref name="path"/> is missing or a YAML this launcher wrote, so it can be replaced without asking.</summary>
    public static bool IsOwnYaml(string path)
    {
        if (!File.Exists(path)) return true;
        try { return new FileInfo(path).Length < 65536 && File.ReadAllText(path).Contains("saved by Breath of Fire Companion", StringComparison.Ordinal); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return false; }
    }

    public static void WriteYaml(string path, string yaml)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, yaml, new UTF8Encoding(false));
    }

    // ---------------------------------------------------------------- testing the connection

    /// <summary>The addresses the game tries, in order (connect_any): a ws:// or wss:// address as given; otherwise
    /// wss first, then ws. A host with its own :port keeps it; otherwise the Port row is added.</summary>
    public static IReadOnlyList<Uri> ServerUris(string host, string port)
    {
        var text = host.Trim();
        var schemeAt = text.IndexOf("://", StringComparison.Ordinal);
        var rest = (schemeAt >= 0 ? text[(schemeAt + 3)..] : text).TrimEnd('/');
        var hostPort = rest.Contains(':') ? rest : rest + ":" + NativeConfig.PortText(port);
        var uris = new List<Uri>();
        void Add(string scheme) { if (Uri.TryCreate(scheme + "://" + hostPort, UriKind.Absolute, out var uri)) uris.Add(uri); }
        if (text.StartsWith("wss://", StringComparison.OrdinalIgnoreCase)) Add("wss");
        else if (text.StartsWith("ws://", StringComparison.OrdinalIgnoreCase)) Add("ws");
        else { Add("wss"); Add("ws"); }
        return uris;
    }

    /// <summary>Connects as the game would, reads RoomInfo, sends Connect (as a tracker, with the game named so the server
    /// still checks the slot's game, version and password) and reports the answer in plain words. Never longer than
    /// <paramref name="timeout"/> plus a moment to close politely.</summary>
    public static async Task<Outcome> TestConnectionAsync(string host, string port, string slot, string password, TimeSpan timeout, CancellationToken cancel)
    {
        if (string.IsNullOrWhiteSpace(host)) return new(false, "Enter the room's Server first (for example archipelago.gg).");
        var stripped = host.Trim();
        var schemeAt = stripped.IndexOf("://", StringComparison.Ordinal);
        if ((schemeAt >= 0 ? stripped[(schemeAt + 3)..] : stripped).TrimEnd('/').Contains('/'))
            return new(false, "The Server row should hold only the address, such as archipelago.gg, not a web page link. The Port is the number after the colon in the room's address.");
        if (string.IsNullOrWhiteSpace(slot)) return new(false, "Enter your Slot name first: the name in your player YAML.");
        var uris = ServerUris(host, port);
        if (uris.Count == 0) return new(false, $"\"{host.Trim()}\" is not a server address. Enter it as the room page shows it, for example archipelago.gg.");
        var where = uris[0].Host + ":" + uris[0].Port;

        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        deadline.CancelAfter(timeout);
        ClientWebSocket? socket = null;
        try
        {
            for (var i = 0; i < uris.Count && socket is null; i++)
            {
                var attempt = new ClientWebSocket();
                attempt.Options.KeepAliveInterval = TimeSpan.Zero;
                // The secure attempt may not take the whole budget when a plain one follows (a plain server answers TLS with garbage).
                using var step = CancellationTokenSource.CreateLinkedTokenSource(deadline.Token);
                if (i + 1 < uris.Count) step.CancelAfter(TimeSpan.FromTicks(timeout.Ticks / 2));
                try
                {
                    await attempt.ConnectAsync(uris[i], step.Token).ConfigureAwait(false);
                    socket = attempt;
                }
                catch (Exception error) when (error is WebSocketException or HttpRequestException or IOException or OperationCanceledException)
                {
                    attempt.Dispose();
                    cancel.ThrowIfCancellationRequested();
                    if (deadline.IsCancellationRequested) break;
                }
            }
            if (socket is null)
            {
                cancel.ThrowIfCancellationRequested();
                if (deadline.IsCancellationRequested) return TimedOut(where, timeout);
                return new(false, $"Could not reach a room at {where}. Check the Server and Port (the Port changes when an archipelago.gg room restarts), " +
                    "that the room is running (an archipelago.gg room goes to sleep when nobody plays: open its room page to wake it), and your internet connection.");
            }

            string? seed = null;
            while (true)
            {
                var packets = await ReceiveAsync(socket, deadline.Token).ConfigureAwait(false);
                if (packets is null) return new(false, $"The server at {where} closed the connection before answering. It may not be an Archipelago room.");
                using (packets)
                {
                    if (packets.RootElement.ValueKind != JsonValueKind.Array) continue;
                    foreach (var packet in packets.RootElement.EnumerateArray())
                    {
                        var cmd = packet.TryGetProperty("cmd", out var c) ? c.GetString() : null;
                        if (cmd == "RoomInfo")
                        {
                            seed = packet.TryGetProperty("seed_name", out var s) ? s.GetString() : null;
                            await SendConnectAsync(socket, slot.Trim(), password, deadline.Token).ConfigureAwait(false);
                        }
                        else if (cmd == "ConnectionRefused")
                        {
                            var errors = packet.TryGetProperty("errors", out var e) && e.ValueKind == JsonValueKind.Array
                                ? e.EnumerateArray().Select(x => x.GetString() ?? "").ToArray() : Array.Empty<string>();
                            return new(false, Refusal(errors, slot.Trim(), where));
                        }
                        else if (cmd == "Connected")
                        {
                            var game = GameName;
                            if (packet.TryGetProperty("slot", out var slotId) && packet.TryGetProperty("slot_info", out var info) && info.ValueKind == JsonValueKind.Object
                                && info.TryGetProperty(slotId.GetRawText(), out var mine) && mine.TryGetProperty("game", out var g) && g.GetString() is { Length: > 0 } named)
                                game = named;
                            return new(true, $"Connected to the room at {where} as {slot.Trim()} ({game})" + (seed is { Length: > 0 } ? $", seed {seed}." : ".")
                                + " The settings are right: the game connects the same way.");
                        }
                    }
                }
            }
        }
        catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
        {
            return TimedOut(where, timeout);
        }
        catch (Exception error) when (error is WebSocketException or IOException or JsonException)
        {
            return new(false, $"The connection to {where} broke off: {error.Message}");
        }
        finally
        {
            if (socket is not null)
            {
                if (socket.State == WebSocketState.Open)
                    try
                    {
                        using var close = new CancellationTokenSource(TimeSpan.FromSeconds(2));
                        await socket.CloseAsync(WebSocketCloseStatus.NormalClosure, "Connection test done", close.Token).ConfigureAwait(false);
                    }
                    catch (Exception error) when (error is WebSocketException or IOException or OperationCanceledException) { }
                socket.Dispose();
            }
        }
    }

    private static Outcome TimedOut(string where, TimeSpan timeout) =>
        new(false, $"The server at {where} did not answer within {timeout.TotalSeconds:0} seconds. Check the Server and Port, and that the room is running (an archipelago.gg room goes to sleep when nobody plays: open its room page to wake it).");

    /// <summary>The server's refusal reasons (network protocol.md, ConnectionRefused) in plain words.</summary>
    public static string Refusal(IReadOnlyCollection<string> errors, string slot, string where)
    {
        var parts = new List<string>();
        if (errors.Contains("InvalidSlot")) parts.Add($"The room has no player named \"{slot}\". The Slot name must match the name in your player YAML exactly, capital letters included.");
        if (errors.Contains("InvalidGame")) parts.Add($"\"{slot}\" in this room is not a Breath of Fire player. Check the Slot name: it may be someone else's.");
        if (errors.Contains("InvalidPassword")) parts.Add("The password is wrong, or the room needs one and none is set. Enter the room's password in the Password row.");
        if (errors.Contains("IncompatibleVersion")) parts.Add($"The room's server is a version of Archipelago this game cannot use (the game speaks Archipelago {ApVersion}). Generate and host the room with Archipelago {ApVersion}, or get the game version made for the room's.");
        if (errors.Contains("InvalidItemsHandling")) parts.Add("The server refused how the test asks for items. Please report this.");
        if (parts.Count == 0) parts.Add($"The room at {where} refused the connection" + (errors.Count > 0 ? " (" + string.Join(", ", errors) + ")." : "."));
        return string.Join(" ", parts);
    }

    private static async Task SendConnectAsync(ClientWebSocket socket, string slot, string password, CancellationToken token)
    {
        var connect = new object[]
        {
            new Dictionary<string, object?>
            {
                ["cmd"] = "Connect", ["password"] = password, ["game"] = GameName, ["name"] = slot, ["uuid"] = "companion-test",
                ["version"] = new Dictionary<string, object> { ["major"] = 0, ["minor"] = 6, ["build"] = 8, ["class"] = "Version" },
                // A tracker sends no locations; with the game named the server still checks the slot's game, version and password.
                ["items_handling"] = 0, ["tags"] = new[] { "Tracker" }, ["slot_data"] = false,
            },
        };
        await socket.SendAsync(JsonSerializer.SerializeToUtf8Bytes(connect), WebSocketMessageType.Text, true, token).ConfigureAwait(false);
    }

    /// <summary>One whole text message as JSON, or null when the server closed. Messages over 64 MB are refused.</summary>
    private static async Task<JsonDocument?> ReceiveAsync(ClientWebSocket socket, CancellationToken token)
    {
        var buffer = new byte[64 * 1024];
        using var message = new MemoryStream();
        while (true)
        {
            var result = await socket.ReceiveAsync(buffer, token).ConfigureAwait(false);
            if (result.MessageType == WebSocketMessageType.Close) return null;
            message.Write(buffer, 0, result.Count);
            if (message.Length > 64L * 1024 * 1024) throw new IOException("The server sent a message larger than 64 MB.");
            if (result.EndOfMessage) break;
        }
        return JsonDocument.Parse(message.ToArray());
    }
}
