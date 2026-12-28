package org.breathoffire.companion;

import android.content.Intent;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.RelativeLayout;
import org.libsdl.app.SDLActivity;

/**
 * The game. It runs in its own process (android:process=":game"), so every start is a clean one and a crash cannot take
 * the Companion down with it. The Companion passes the command line in "companion.arguments".
 */
public final class GameActivity extends SDLActivity {
    static native void nativeButtons(int buttons);
    static native void nativeCommand(int which, boolean down);
    static native int nativeState();
    static native int nativeBackButton(int which);
    static native void nativeStop();
    static native void nativePause(boolean paused);

    private TouchOverlay overlay;

    @Override protected String[] getLibraries() { return new String[] {"main"}; }

    @Override protected String[] getArguments() {
        final String[] args = getIntent().getStringArrayExtra("companion.arguments");
        return args == null ? new String[0] : args;
    }

    /** The manifest and the player's own rotation lock decide, not the window size SDL asked for. */
    @Override public void setOrientationBis(int w, int h, boolean resizable, String hint) { }

    @Override protected void onCreate(Bundle saved) {
        // The engine's folder for everything it reads and writes (android_host, host_paths.c): set before it is loaded.
        final String folder = getIntent().getStringExtra("companion.sessionDirectory");
        try { if (folder != null) android.system.Os.setenv("SNESRECOMP_DATA_DIR", folder, true); } catch (android.system.ErrnoException ignored) { }
        super.onCreate(saved);
        if (mBrokenLibraries) return;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28)
            getWindow().getAttributes().layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                    ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                    : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        mLayout.setBackgroundColor(Color.rgb(8, 17, 25));
        overlay = new TouchOverlay(this);
        addContentView(overlay, new ViewGroup.LayoutParams(-1, -1));
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::back);
        immersive();
    }

    /** In portrait the picture takes the top and the controls get the rest; in landscape it fills the screen. */
    void setPicture(int top, int height) {
        final View surface = mSurface;
        if (surface == null) return;
        final int h = height <= 0 ? -1 : height, t = height <= 0 ? 0 : top;
        final ViewGroup.LayoutParams now = surface.getLayoutParams();
        if (now instanceof RelativeLayout.LayoutParams && now.height == h && ((RelativeLayout.LayoutParams) now).topMargin == t) return;
        final RelativeLayout.LayoutParams p = new RelativeLayout.LayoutParams(-1, h);
        p.topMargin = t;
        surface.post(() -> surface.setLayoutParams(p));      // called while the overlay is being laid out
    }

    View picture() { return mSurface; }

    /** Back opens the settings menu, and closes whatever is open; it never throws the player out of the game. */
    private void back() {
        if (mBrokenLibraries) { finish(); return; }
        if (overlay != null && overlay.closePanel()) return;
        nativeCommand(0, true); nativeCommand(0, false);
    }

    @Override public void onBackPressed() { back(); }

    private final int[] backHeld = {-1, -1};     // the command each back button is holding down

    /** A handheld's back buttons (reported as C and Z, which SDL has no name for): one shortcut each, chosen in the Companion. */
    private boolean backButton(KeyEvent e) {
        final int which = e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_C ? 0 : e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_Z ? 1 : -1;
        if (which < 0 || mBrokenLibraries) return false;
        if (e.getAction() == KeyEvent.ACTION_DOWN) {
            if (e.getRepeatCount() > 0 || backHeld[which] >= 0) return true;
            final int command = nativeBackButton(which);
            if (command < 0) return false;
            if (overlay != null) { overlay.controllerUsed(); overlay.closePanel(); }
            backHeld[which] = command;
            nativeCommand(command, true);
            return true;
        }
        if (e.getAction() != KeyEvent.ACTION_UP || backHeld[which] < 0) return false;
        releaseBackButton(which);
        return true;
    }

    private void releaseBackButton(int which) {
        final int command = backHeld[which];
        backHeld[which] = -1;
        if (command >= 0) nativeCommand(command, false);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (backButton(e)) return true;
        final InputDevice d = e.getDevice();
        final boolean pad = KeyEvent.isGamepadButton(e.getKeyCode()) ||
                d != null && (d.supportsSource(InputDevice.SOURCE_GAMEPAD) || d.supportsSource(InputDevice.SOURCE_JOYSTICK));
        if (e.getKeyCode() == KeyEvent.KEYCODE_BACK && !pad && !mBrokenLibraries) {
            if (e.getAction() == KeyEvent.ACTION_UP && !e.isCanceled()) back();
            return true;
        }
        if (pad && e.getAction() == KeyEvent.ACTION_DOWN && overlay != null) overlay.controllerUsed();
        return super.dispatchKeyEvent(e);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) { immersive(); return; }
        if (overlay != null) overlay.releaseAll();
        releaseBackButton(0); releaseBackButton(1);
    }

    @Override protected void onPause() { if (overlay != null) overlay.releaseAll(); super.onPause(); }

    @Override protected void onNewIntent(Intent intent) { super.onNewIntent(intent); }

    /** SDL asks for a normal window once as it starts, after onCreate: on Android 10 and older that brings the status
     *  bar back over the top of the picture, for good. Called by the overlay's poll. */
    void keepFullScreen() {
        if ((getWindow().getAttributes().flags & WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN) != 0) immersive();
    }

    @SuppressWarnings("deprecation")
    private void immersive() {
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            final android.view.WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(android.view.WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }
}
