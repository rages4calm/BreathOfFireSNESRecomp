using Android.App;
using Android.Content;
using Android.Content.PM;
using Avalonia;
using Avalonia.Android;
using Companion.Launcher.Android;
using Companion.Launcher.Avalonia;
using Companion.Launcher.Core;

namespace BreathOfFire.Companion;

/// <summary>The Companion on Android. The game folder is <c>files/game</c> in the app's private storage: the packaged data files
/// are laid out there on the first start of each version, beside the player's config.ini, saves, music and languages.</summary>
[Activity(Label = "Breath of Fire", MainLauncher = true, Exported = true, Theme = "@style/CompanionTheme", LaunchMode = LaunchMode.SingleTop,
    ConfigurationChanges = ConfigChanges.Orientation | ConfigChanges.ScreenSize | ConfigChanges.ScreenLayout | ConfigChanges.SmallestScreenSize | ConfigChanges.UiMode | ConfigChanges.Keyboard | ConfigChanges.KeyboardHidden | ConfigChanges.Density)]
[IntentFilter(new[] { Intent.ActionMain }, Categories = new[] { Intent.CategoryLeanbackLauncher })]
public sealed class MainActivity : AvaloniaMainActivity
{
    private GameLauncher? launches;
    private AndroidControllers? controllers;

    protected override void OnCreate(Android.OS.Bundle? state)
    {
        var files = FilesDir!.AbsolutePath;
        var game = Path.Combine(files, "game");
        InstallGameFiles(game);
        launches = new GameLauncher(this);
        // The updater compares releases with this; .NET has no entry assembly here to read it from.
        global::Companion.Launcher.Updates.UpdateEnvironment.InstalledVersion ??= PackageManager!.GetPackageInfo(PackageName!, 0)!.VersionName;
        controllers ??= new AndroidControllers(this);
        HostPlatform.PackageGameRunning = GameRunning;
        CompanionApp.AdapterFactory = () => new GameAdapter(Path.Combine(files, "companion"), game);
        CompanionApp.LaunchServiceFactory = () => launches;
        CompanionApp.ControllerBackendFactory = () => controllers.Backend;
        CompanionApp.SoundOutputFactory = () => new AndroidUiSoundOutput();
        base.OnCreate(state);
    }

    /// <summary>Copies the packaged data files out when this build has not done it yet. The player's own files have other names.</summary>
    private void InstallGameFiles(string folder)
    {
        var stamp = Path.Combine(folder, ".installed");
        var build = PackageManager!.GetPackageInfo(PackageName!, 0)!.LastUpdateTime.ToString(System.Globalization.CultureInfo.InvariantCulture);
        if (File.Exists(stamp) && File.ReadAllText(stamp) == build) return;
        Directory.CreateDirectory(folder);
        Copy("game", folder);
        File.WriteAllText(stamp, build);

        void Copy(string from, string to)
        {
            foreach (var name in Assets!.List(from) ?? Array.Empty<string>())
            {
                var asset = from + "/" + name;
                var target = Path.Combine(to, name);
                if (Assets.List(asset) is { Length: > 0 }) { Directory.CreateDirectory(target); Copy(asset, target); continue; }
                using (var input = Assets.Open(asset))
                using (var output = File.Create(target + ".new")) input.CopyTo(output);
                File.Move(target + ".new", target, overwrite: true);
            }
        }
    }

    private bool GameRunning() =>
        ((ActivityManager)GetSystemService(ActivityService)!).RunningAppProcesses?.Any(process => process.ProcessName == PackageName + GameLauncher.ProcessSuffix) == true
        && launches?.Playing == true;

    public override bool DispatchKeyEvent(Android.Views.KeyEvent? e) => controllers?.Handle(e) == true || base.DispatchKeyEvent(e);
    public override bool DispatchGenericMotionEvent(Android.Views.MotionEvent? e) => controllers?.Handle(e) == true || base.DispatchGenericMotionEvent(e);
    protected override void OnDestroy() { if (IsFinishing) { controllers?.Dispose(); controllers = null; } base.OnDestroy(); }
    protected override void OnActivityResult(int code, Result result, Intent? data)
    {
        if (launches?.Returned(code) != true) base.OnActivityResult(code, result, data);
    }
}

/// <summary>Starts java/GameActivity.java, which is not a .NET type, with the adapter's command line and the game folder.</summary>
internal sealed class GameLauncher(Activity owner) : IGameLaunchService
{
    public const string ProcessSuffix = ":game";
    private const int RequestCode = 17494;
    private TaskCompletionSource? pending;
    public bool Playing => pending is not null;

    public Task RunAsync(LaunchPlan plan, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (pending is not null) throw new InvalidOperationException("The game is already running.");
        if (plan.Executable != HostPlatform.PackageRoute) throw new InvalidOperationException("This launch plan is not for the packaged game.");
        var intent = new Intent();
        intent.SetClassName(owner, "org.breathoffire.companion.GameActivity");
        intent.PutExtra("companion.arguments", plan.Arguments.ToArray());
        intent.PutExtra("companion.sessionDirectory", plan.WorkingDirectory);
        var run = pending = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        try { owner.StartActivityForResult(intent, RequestCode); }
        catch { pending = null; throw; }
        return run.Task;
    }

    public bool Returned(int code)
    {
        if (code != RequestCode) return false;
        var run = pending; pending = null;
        run?.TrySetResult();
        return true;
    }
}

[Application]
public sealed class CompanionAndroidApp(nint reference, Android.Runtime.JniHandleOwnership ownership) : AvaloniaAndroidApplication<CompanionApp>(reference, ownership)
{
    protected override AppBuilder CustomizeAppBuilder(AppBuilder builder) => base.CustomizeAppBuilder(builder).WithInterFont();
}
