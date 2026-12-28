package org.breathoffire.companion;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Build;
import android.os.SystemClock;
import android.util.SparseArray;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import org.libsdl.app.SDLActivity;

/**
 * Breath of Fire's touch controls: one view, drawn with vectors in the look of the game's own battle commands (square
 * red and blue tiles in a twisted gold frame; the pressed look is the game's selected look). All art here is original.
 *
 * Every finger is tracked on its own. Face buttons can be slid between. The direction pad appears under the thumb. A tap
 * on the picture itself goes to the game as a click, which moves its cursor there and confirms (src/bof_mouse.c), or
 * turns the page in a text box. Labels and the buttons shown follow what the player is doing (src/bof_touch.c).
 */
@SuppressLint("ViewConstructor")
final class TouchOverlay extends View {
    private static final int NAVY = 0xFF102131, RED = 0xFF8C0A0A, RED_LIT = 0xFFE70000, BLUE = 0xFF003184, GOLD = 0xFFC9A54C, GOLD_DARK = 0xFF735221,
            GOLD_LIT = 0xFFF3DB8B, WHITE = 0xFFF7F7E7, SILVER = 0xFFADADB5, GLOW = 0xFF4F86FF;
    private static final int CMD_SETTINGS = 0, CMD_TURBO = 1, CMD_REWIND = 2, CMD_STATES = 3, CMD_GUIDE = 6, CMD_MAP = 7;
    private static final int LIGHT = 1, FULL = 2;
    private static final int LABEL_BOTH = 0, LABEL_ICON = 1, LABEL_SNES = 2;

    private final GameActivity game;
    private final SharedPreferences prefs;
    private final TouchLayout layout = new TouchLayout();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final RectF rect = new RectF();
    private final float dp;

    private static final class Finger { int id; TouchLayout.Item item; boolean pad, picture, row; float x, y, startX, startY; int device; }
    private final SparseArray<Finger> fingers = new SparseArray<>();
    private final float[] press = new float[TouchLayout.COUNT];      // 0 idle .. 1 pressed, for drawing only
    private final float[] shown = new float[TouchLayout.COUNT];      // 0 gone .. 1 there
    private final boolean[] held = new boolean[TouchLayout.COUNT];
    private static final int MIN_PRESS_MS = 50;                       // three game frames: a quicker tap would fall between two reads of the pad
    private final long[] pressedAt = new long[TouchLayout.COUNT];
    private final Runnable late = this::send;
    private int sent, padDir, state, tapButtons, ask;
    private boolean ready, running, controller, turbo, turboHeld;
    private boolean rewind;   // the launcher's Rewind switch is on
    private float padCx, padCy, knobX, knobY, padFade, runGlow, presence = 1;
    private long lastTouch, lastDraw, tapUntil;

    // player's settings
    private boolean floating, fade, contrast, alwaysRun, tapMenus;
    private int haptics, labels;
    private float opacity;

    private boolean panel, options, editing, confirmQuit;
    private TouchLayout.Item selected;
    private float grabX, grabY, pinchStart, pinchScale;
    private int insetL, insetT, insetR, insetB;
    private float deckTop;
    private final java.util.ArrayList<Row> rows = new java.util.ArrayList<>();
    private static final class Row { final RectF r = new RectF(); String title, value; Runnable action, up; boolean strong, pressed; }

    TouchOverlay(GameActivity game) {
        super(game);
        this.game = game;
        dp = getResources().getDisplayMetrics().density;
        prefs = game.getSharedPreferences("touch", Context.MODE_PRIVATE);
        text.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        text.setTextAlign(Paint.Align.CENTER);
        stroke.setStyle(Paint.Style.STROKE); stroke.setStrokeJoin(Paint.Join.ROUND); stroke.setStrokeCap(Paint.Cap.ROUND);
        java.util.Arrays.fill(shown, 1);
        lastTouch = SystemClock.uptimeMillis();
        readPrefs();
        setContentDescription("Touch controls");
        setOnApplyWindowInsetsListener((v, insets) -> { readInsets(insets); arrange(); return insets; });
        post(poll);
    }

    private void readPrefs() {
        floating = prefs.getBoolean("floating", true); fade = prefs.getBoolean("fade", true);
        contrast = prefs.getBoolean("contrast", false); alwaysRun = prefs.getBoolean("always_run", false);
        tapMenus = prefs.getBoolean("tap", true);
        haptics = prefs.getInt("haptics", LIGHT); labels = prefs.getInt("labels", LABEL_BOTH);
        opacity = prefs.getFloat("opacity", 0.8f); layout.userScale = prefs.getFloat("size", 1); layout.mirrored = prefs.getBoolean("mirror", false);
    }

    @SuppressWarnings("deprecation")
    private void readInsets(WindowInsets w) {
        insetL = insetT = insetR = insetB = 0;
        if (Build.VERSION.SDK_INT >= 28 && w.getDisplayCutout() != null) {
            insetL = w.getDisplayCutout().getSafeInsetLeft(); insetT = w.getDisplayCutout().getSafeInsetTop();
            insetR = w.getDisplayCutout().getSafeInsetRight(); insetB = w.getDisplayCutout().getSafeInsetBottom();
        }
    }

    // ------------------------------------------------------------------------------------------------ layout

    @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) { super.onSizeChanged(w, h, oldW, oldH); releaseAll(); arrange(); }

    private void arrange() {
        final int w = getWidth(), h = getHeight();
        if (w == 0 || h == 0) return;
        final int form = TouchLayout.formFor(w / dp, h / dp);
        layout.defaults(form);
        layout.decode(prefs.getString("layout." + TouchLayout.FORM_KEYS[form], null));
        placeItems();
        if (form == TouchLayout.PORTRAIT) {
            final int pictureH = Math.round(Math.min(w * 0.75f, h * 0.52f));
            deckTop = insetT + pictureH;
            game.setPicture(insetT, pictureH);
        } else { deckTop = 0; game.setPicture(0, 0); }
        final TouchLayout.Item pad = layout.items[TouchLayout.PAD];
        padCx = pad.cx; padCy = pad.cy;
        if (panel) buildPanel();
        invalidate();
    }

    private void placeItems() {
        final float side = layout.form == TouchLayout.PORTRAIT ? 4 * dp : 12 * dp;
        layout.place(dp, Math.max(insetL, side), insetT + 2 * dp, getWidth() - Math.max(insetR, side), getHeight() - Math.max(insetB, 10 * dp));
    }

    // ------------------------------------------------------------------------------------------------ input

    @Override public boolean performClick() { return super.performClick(); }

    @SuppressLint("ClickableViewAccessibility")
    @Override public boolean onTouchEvent(MotionEvent e) {
        final int action = e.getActionMasked(), index = e.getActionIndex();
        lastTouch = SystemClock.uptimeMillis();
        if (controller && action == MotionEvent.ACTION_DOWN) { controller = false; padGraceUntil = lastTouch + 1500; }
        if (editing) { edit(e); return true; }
        switch (action) {
            case MotionEvent.ACTION_DOWN: case MotionEvent.ACTION_POINTER_DOWN: down(e, index); break;
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    final Finger f = fingers.get(e.getPointerId(i));
                    if (f != null) move(f, e.getX(i), e.getY(i), e.getPressure(i));
                }
                break;
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_POINTER_UP: up(e.getPointerId(index), e.getX(index), e.getY(index), false); break;
            case MotionEvent.ACTION_CANCEL: releaseAll(); break;
            default: break;
        }
        send();
        invalidate();
        return true;
    }

    private void down(MotionEvent e, int index) {
        final Finger f = new Finger();
        f.id = e.getPointerId(index); f.x = f.startX = e.getX(index); f.y = f.startY = e.getY(index); f.device = e.getDeviceId();
        fingers.put(f.id, f);
        if (panel) {
            f.row = true;
            for (Row r : rows) if (r.r.contains(f.x, f.y)) { r.pressed = true; tick(HapticFeedbackConstants.VIRTUAL_KEY, LIGHT); }
            return;
        }
        final TouchLayout.Item hit = layout.hit(f.x, f.y, state);
        if (hit != null) { f.item = hit; pressed(hit, true); return; }
        final TouchLayout.Item pad = layout.items[TouchLayout.PAD];
        if (!padHeld() && layout.inPadZone(f.x, f.y, deckTop)) {
            f.pad = true;
            final float room = Math.max(pad.hw * 0.72f, 64 * dp);
            if (floating) { padCx = layout.padX(f.x, room); padCy = layout.padY(f.y, room); } else { padCx = pad.cx; padCy = pad.cy; }
            steer(f);
            return;
        }
        f.picture = true;
        if (state == TouchLayout.DIALOGUE && tapMenus) { tapButtons = TouchLayout.SNES_A; tapUntil = SystemClock.uptimeMillis() + 90; }
        else pointer(f, MotionEvent.ACTION_DOWN, e.getPressure(index));
    }

    private void move(Finger f, float x, float y, float pressure) {
        f.x = x; f.y = y;
        if (f.row) { for (Row r : rows) r.pressed = r.pressed && r.r.contains(x, y); return; }
        if (f.pad) { steer(f); return; }
        if (f.picture) { if (state != TouchLayout.DIALOGUE) pointer(f, MotionEvent.ACTION_MOVE, pressure); return; }
        if (f.item == null || !TouchLayout.isFace(f.item.id)) return;
        final TouchLayout.Item now = layout.hit(x, y, state);         // slide from one face button to the next
        if (now != null && now != f.item && TouchLayout.isFace(now.id)) { pressed(f.item, false); f.item = now; pressed(now, true); }
    }

    private void up(int id, float x, float y, boolean cancelled) {
        final Finger f = fingers.get(id);
        if (f == null) return;
        fingers.remove(id);
        if (f.row) {
            Row chosen = null;
            for (Row r : rows) { if (r.pressed && r.r.contains(x, y)) chosen = r; r.pressed = false; }
            if (chosen != null && !cancelled) chosen.action.run();
            else if (!cancelled && chosen == null && !panelRect.contains(x, y) && !panelRect.contains(f.startX, f.startY)) closePanel();
            return;
        }
        if (f.pad) { padDir = 0; running = false; knobX = knobY = 0; }
        else if (f.picture) pointer(f, MotionEvent.ACTION_UP, 0);
        else if (f.item != null) pressed(f.item, false);
    }

    /** A finger on the picture reaches SDL as an ordinary touch, in the picture's own coordinates. */
    private void pointer(Finger f, int action, float pressure) {
        if (!tapMenus && state != TouchLayout.PANEL && state != TouchLayout.STATES && state != TouchLayout.GUIDE) return;
        final View s = game.picture();
        if (s == null || s.getWidth() == 0 || s.getHeight() == 0) return;
        SDLActivity.onNativeTouch(f.device, f.id, action, (f.x - s.getLeft()) / s.getWidth(), (f.y - s.getTop()) / s.getHeight(), Math.min(1, pressure));
    }

    private boolean padHeld() { for (int i = 0; i < fingers.size(); i++) if (fingers.valueAt(i).pad) return true; return false; }

    private void steer(Finger f) {
        final TouchLayout.Item pad = layout.items[TouchLayout.PAD];
        final float dx = f.x - padCx, dy = f.y - padCy, d = (float) Math.hypot(dx, dy), max = pad.hw * 0.42f;
        final int dir = TouchLayout.direction(dx, dy, 10 * dp, padDir);
        if (dir != padDir) { padDir = dir; if (dir != 0) tick(HapticFeedbackConstants.CLOCK_TICK, FULL); }
        final float k = d > max ? max / d : 1;
        knobX = dx * k; knobY = dy * k;
        final boolean run = state == TouchLayout.FIELD && dir != 0 && (alwaysRun || d > pad.hw * (running ? 0.80f : 0.92f));
        if (run != running) { running = run; if (run && !alwaysRun) tick(HapticFeedbackConstants.CLOCK_TICK, LIGHT); }
    }

    private void pressed(TouchLayout.Item i, boolean down) {
        held[i.id] = down;
        if (down && i.id == TouchLayout.MAP) mapBits = TouchLayout.bits(i.id, state);
        if (down) { pressedAt[i.id] = SystemClock.uptimeMillis(); press[i.id] = 1; tick(HapticFeedbackConstants.VIRTUAL_KEY, LIGHT); }
        if (i.id == TouchLayout.FAST) {
            // tap = keep it on, hold = only while held
            if (down) { if (!turbo) { turbo = true; GameActivity.nativeCommand(CMD_TURBO, true); turboHeld = true; } else turboHeld = false; turboDown = SystemClock.uptimeMillis(); }
            else if (!turboHeld || SystemClock.uptimeMillis() - turboDown > 350) stopTurbo();
        }
        if (i.id == TouchLayout.SYSTEM && !down) openPanel();
        if (i.id == TouchLayout.MAP && !down && mapBits == 0 && state == TouchLayout.FIELD) GameActivity.nativeCommand(CMD_MAP, true);
    }
    private long turboDown, padGraceUntil;
    private void stopTurbo() { if (turbo) { turbo = false; GameActivity.nativeCommand(CMD_TURBO, false); } }

    private void send() {
        int b = padDir;
        final long now = SystemClock.uptimeMillis();
        boolean lingering = false;
        for (int i = 0; i < TouchLayout.COUNT; i++) {
            final boolean brief = !held[i] && now - pressedAt[i] < MIN_PRESS_MS;
            lingering |= brief;
            if (held[i] || brief) b |= i == TouchLayout.MAP ? mapBits : TouchLayout.bits(i, state);
        }
        if (lingering) { removeCallbacks(late); postDelayed(late, MIN_PRESS_MS); }
        if (running) b |= TouchLayout.SNES_B;
        if (SystemClock.uptimeMillis() < tapUntil) b |= tapButtons;
        if (panel || editing) b = 0;
        if (startUntil > SystemClock.uptimeMillis()) b |= startButton;
        if (b != sent && ready) { sent = b; GameActivity.nativeButtons(b); }
    }
    private long startUntil;      // the panel's Start and Select rows: a short press
    private int startButton;
    private int mapBits;          // Start, or 0 for the map, as it was when the finger went down
    private void brief(int button) { closePanel(); startButton = button; startUntil = SystemClock.uptimeMillis() + 120; send(); }

    void releaseAll() {
        for (int i = 0; i < fingers.size(); i++) if (fingers.valueAt(i).picture) pointer(fingers.valueAt(i), MotionEvent.ACTION_UP, 0);
        fingers.clear(); java.util.Arrays.fill(held, false); java.util.Arrays.fill(pressedAt, 0); padDir = 0; running = false; knobX = knobY = 0; tapUntil = startUntil = 0;
        for (Row r : rows) r.pressed = false;
        if (ready) stopTurbo();
        send(); invalidate();
    }

    void controllerUsed() { if (!controller && SystemClock.uptimeMillis() > padGraceUntil && !panel && !editing) { controller = true; releaseAll(); } }

    private void tick(int kind, int level) { if (haptics >= level) performHapticFeedback(kind); }

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            int s = 0;
            try { s = GameActivity.nativeState(); } catch (UnsatisfiedLinkError ignored) { }
            final boolean now = (s & 0x200) != 0;
            if (now && !ready) { ready = true; sent = -1; send(); }
            rewind = (s & 0x400) != 0;
            final int asks = (s & 0x800) != 0 ? TouchLayout.A : (s & 0x1000) != 0 ? TouchLayout.X : 0;
            if (asks != ask) { ask = asks; invalidate(); }
            if ((s & 0x100) == 0) { if (controller) { controller = false; invalidate(); } }
            final int next = s & 0xFF;
            if (next != state) {
                state = next;
                for (int i = 0; i < fingers.size(); i++) {      // a button that just went away lets go
                    final Finger f = fingers.valueAt(i);
                    if (f.item != null && !TouchLayout.shownIn(f.item.id, state)) { pressed2(f.item); f.item = null; }
                }
                if (state != TouchLayout.FIELD) running = false;
                invalidate();
            }
            send();
            game.keepFullScreen();
            postDelayed(this, 33);
        }
    };
    private void pressed2(TouchLayout.Item i) { held[i.id] = false; if (i.id == TouchLayout.FAST) stopTurbo(); }

    // ------------------------------------------------------------------------------------------------ system panel

    private final RectF panelRect = new RectF();

    boolean closePanel() {
        if (editing) { finishEditing(); return true; }
        if (options) { options = false; buildPanel(); invalidate(); return true; }
        if (!panel) return false;
        panel = confirmQuit = false; rows.clear(); GameActivity.nativePause(false); invalidate();
        return true;
    }

    private void openPanel() {
        releaseAll(); panel = true; options = confirmQuit = false; GameActivity.nativePause(true); buildPanel(); invalidate();
    }

    /** Leaves the panel first, so the key reaches a running game. */
    private void command(int which) { closePanel(); GameActivity.nativeCommand(which, true); postDelayed(() -> GameActivity.nativeCommand(which, false), 80); }

    private void row(String title, String value, Runnable action) { row(title, value, action, false); }
    private void row(String title, String value, Runnable action, boolean strong) {
        final Row r = new Row(); r.title = title; r.value = value; r.action = action; r.strong = strong; rows.add(r);
    }

    private static String pick(int i, String... names) { return names[Math.max(0, Math.min(names.length - 1, i))]; }
    private void flip(String key, boolean value) { prefs.edit().putBoolean(key, value).apply(); readPrefs(); arrange(); }

    private void buildPanel() {
        rows.clear();
        if (!options) {
            row("Resume", null, this::closePanel, true);
            row("Settings", null, () -> command(CMD_SETTINGS));
            row("Field Guide", null, () -> command(CMD_GUIDE));
            row("Save states", null, () -> command(CMD_STATES));
            if (rewind) row("Rewind", null, () -> command(CMD_REWIND));   // switched off in the launcher: no dead row
            row("Start button", null, () -> brief(TouchLayout.SNES_START));
            row("Select button", null, () -> brief(TouchLayout.SNES_SELECT));
            row("Touch controls", null, () -> { options = true; buildPanel(); invalidate(); });
            row("Move buttons", null, this::startEditing);
            row(confirmQuit ? "Tap again to quit" : "Quit game", null, () -> {
                if (confirmQuit) { closePanel(); GameActivity.nativeStop(); } else { confirmQuit = true; buildPanel(); invalidate(); }
            });
        } else {
            row("Back", null, this::closePanel, true);
            row("Size", Math.round(layout.userScale * 100) + "%", () -> { prefs.edit().putFloat("size", next(layout.userScale, 0.8f, 0.9f, 1, 1.1f, 1.2f, 1.3f)).apply(); readPrefs(); arrange(); });
            row("Visibility", Math.round(opacity * 100) + "%", () -> { prefs.edit().putFloat("opacity", next(opacity, 0.4f, 0.6f, 0.8f, 1)).apply(); readPrefs(); arrange(); });
            row("Fade when idle", fade ? "On" : "Off", () -> flip("fade", !fade));
            row("Vibration", pick(haptics, "Off", "Light", "Full"), () -> { prefs.edit().putInt("haptics", (haptics + 1) % 3).apply(); readPrefs(); tick(HapticFeedbackConstants.VIRTUAL_KEY, LIGHT); arrange(); });
            row("Labels", pick(labels, "Words", "Icons only", "SNES letters"), () -> { prefs.edit().putInt("labels", (labels + 1) % 3).apply(); readPrefs(); arrange(); });
            row("Direction pad", floating ? "Follows thumb" : "Stays put", () -> flip("floating", !floating));
            row("Run", alwaysRun ? "Always" : "Push further", () -> flip("always_run", !alwaysRun));
            row("Tap menus and text", tapMenus ? "On" : "Off", () -> flip("tap", !tapMenus));
            row("Left-handed", layout.mirrored ? "On" : "Off", () -> flip("mirror", !layout.mirrored));
            row("High contrast", contrast ? "On" : "Off", () -> flip("contrast", !contrast));
        }
        final boolean tall = layout.form == TouchLayout.PORTRAIT;
        final int cols = tall ? 1 : 2, lines = (rows.size() + cols - 1) / cols;
        final float gap = 8 * dp, pad = 14 * dp, title = 34 * dp;
        final float w = Math.min(getWidth() - 32 * dp, (tall ? 340 : 560) * dp);
        final float rh = Math.max(40 * dp, Math.min(52 * dp, (getHeight() - insetT - insetB - 24 * dp - title - 2 * pad - gap * (lines - 1)) / lines));
        final float h = title + 2 * pad + lines * rh + (lines - 1) * gap;
        panelRect.set((getWidth() - w) / 2, (getHeight() - h) / 2, (getWidth() + w) / 2, (getHeight() + h) / 2);
        final float cw = (w - 2 * pad - gap * (cols - 1)) / cols;
        for (int i = 0; i < rows.size(); i++) {
            final float x = panelRect.left + pad + (i % cols) * (cw + gap), y = panelRect.top + title + pad + (i / cols) * (rh + gap);
            rows.get(i).r.set(x, y, x + cw, y + rh);
        }
    }

    private static float next(float now, float... steps) { for (float s : steps) if (s > now + 0.01f) return s; return steps[0]; }

    // ------------------------------------------------------------------------------------------------ layout editor

    private final RectF barDone = new RectF(), barReset = new RectF(), barHide = new RectF(), barLess = new RectF(), barMore = new RectF();

    private void startEditing() { panel = false; rows.clear(); editing = true; selected = layout.items[TouchLayout.A]; invalidate(); }

    private void finishEditing() {
        prefs.edit().putString("layout." + TouchLayout.FORM_KEYS[layout.form], layout.encode()).apply();
        editing = false; selected = null; GameActivity.nativePause(false); arrange();
    }

    private void edit(MotionEvent e) {
        final float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: {
                grabX = Float.NaN;
                if (barDone.contains(x, y)) { finishEditing(); return; }
                if (barReset.contains(x, y)) { layout.defaults(layout.form); prefs.edit().remove("layout." + TouchLayout.FORM_KEYS[layout.form]).apply(); placeItems(); invalidate(); return; }
                if (selected != null) {
                    if (barHide.contains(x, y)) { if (TouchLayout.canHide(selected.id)) selected.hidden = !selected.hidden; invalidate(); return; }
                    if (barLess.contains(x, y)) { resize(selected.scale - 0.1f); return; }
                    if (barMore.contains(x, y)) { resize(selected.scale + 0.1f); return; }
                }
                TouchLayout.Item best = null; float bestD = Float.MAX_VALUE;
                for (TouchLayout.Item i : layout.items) {
                    final float dx = Math.abs(x - i.cx), dy = Math.abs(y - i.cy);
                    if (dx > i.hw + 10 * dp || dy > i.hh + 10 * dp) continue;
                    final float d = dx * dx + dy * dy; if (d < bestD) { bestD = d; best = i; }
                }
                if (best != null) { selected = best; grabX = x - best.cx; grabY = y - best.cy; tick(HapticFeedbackConstants.VIRTUAL_KEY, LIGHT); }
                break;
            }
            case MotionEvent.ACTION_POINTER_DOWN:
                if (e.getPointerCount() == 2 && selected != null) { pinchStart = spread(e); pinchScale = selected.scale; }
                break;
            case MotionEvent.ACTION_MOVE:
                if (e.getPointerCount() >= 2 && selected != null && pinchStart > 0) resize(pinchScale * spread(e) / pinchStart);
                else if (selected != null && !Float.isNaN(grabX)) layout.moveTo(selected, x - grabX, y - grabY);
                break;
            case MotionEvent.ACTION_POINTER_UP: grabX = Float.NaN; pinchStart = 0; break;
            default: break;
        }
        invalidate();
    }
    private static float spread(MotionEvent e) { return (float) Math.hypot(e.getX(0) - e.getX(1), e.getY(0) - e.getY(1)); }
    private void resize(float s) { selected.scale = TouchLayout.clamp(s, 0.7f, 1.6f); placeItems(); invalidate(); }

    // ------------------------------------------------------------------------------------------------ drawing

    private static float toward(float v, float target, float step) { return v < target ? Math.min(target, v + step) : Math.max(target, v - step); }
    private static int alpha(int color, float a) { return (color & 0xFFFFFF) | (Math.round(((color >>> 24) * TouchLayout.clamp(a, 0, 1))) << 24); }

    @Override protected void onDraw(Canvas c) {
        final long now = SystemClock.uptimeMillis();
        final float ms = Math.min(50, now - lastDraw); lastDraw = now;
        boolean busy = false;
        final boolean portrait = layout.form == TouchLayout.PORTRAIT;
        if (portrait) drawDeck(c);
        final boolean idle = fade && !portrait && fingers.size() == 0 && now - lastTouch > 4000 && !editing && !panel
                && state != TouchLayout.UNKNOWN;        // START must be easy to see
        final float target = controller && !editing ? 0 : idle ? 0.3f : 1;
        final float was = presence;
        presence = toward(presence, target, ms / (target > presence ? 80 : controller ? 200 : 400));
        busy |= was != presence;
        if (!idle && fade && !portrait && state != TouchLayout.UNKNOWN && fingers.size() == 0 && target == 1) postInvalidateDelayed(Math.max(16, 4001 - (now - lastTouch)));
        final float base = presence * (portrait || contrast || editing ? 1 : opacity);
        if (presence > 0.01f) {
            for (TouchLayout.Item i : layout.items) {
                final float want = editing || TouchLayout.visible(i, state) ? 1 : 0, before = shown[i.id];
                shown[i.id] = toward(shown[i.id], want, ms / 140); busy |= before != shown[i.id];
                final boolean lit = held[i.id] || i.id == TouchLayout.FAST && turbo;
                final float pb = press[i.id];
                press[i.id] = lit ? 1 : toward(press[i.id], 0, ms / 120); busy |= pb != press[i.id];
                if (shown[i.id] <= 0.01f) continue;
                final float a = base * shown[i.id] * (editing && i.hidden ? 0.35f : 1);
                if (i.id == TouchLayout.PAD) busy |= drawPad(c, i, a, ms); else drawButton(c, i, a, press[i.id]);
            }
        }
        if (editing) drawEditor(c);
        if (panel) drawPanel(c);
        if (busy) postInvalidateOnAnimation();
    }

    /** The portrait deck: the game's navy window with its silver rim. */
    private void drawDeck(Canvas c) {
        fill.setColor(0xFF081119); c.drawRect(0, deckTop, getWidth(), getHeight(), fill);
        rect.set(5 * dp, deckTop + 6 * dp, getWidth() - 5 * dp, getHeight() - 5 * dp);
        fill.setColor(NAVY); c.drawRoundRect(rect, 14 * dp, 14 * dp, fill);
        stroke.setPathEffect(null); stroke.setColor(0xFF3A4C60); stroke.setStrokeWidth(3.5f * dp); c.drawRoundRect(rect, 14 * dp, 14 * dp, stroke);
        stroke.setColor(0xFFD7DAE2); stroke.setStrokeWidth(1.2f * dp); c.drawRoundRect(rect, 14 * dp, 14 * dp, stroke);
    }

    /** One command tile: navy edge, twisted gold frame, flat colour, icon and word. */
    private void drawTile(Canvas c, float cx, float cy, float hw, float hh, int color, float a, float p) {
        final float r = Math.min(11 * dp, hh * 0.42f), frame = Math.max(2.4f * dp, Math.min(hw, hh) * 0.095f);
        if (p > 0) {   // a ring that shows around the finger
            stroke.setPathEffect(null); stroke.setStrokeWidth(3 * dp); stroke.setColor(alpha(GOLD_LIT, a * p * 0.75f));
            rect.set(cx - hw - 6 * dp, cy - hh - 6 * dp, cx + hw + 6 * dp, cy + hh + 6 * dp); c.drawRoundRect(rect, r + 6 * dp, r + 6 * dp, stroke);
        }
        rect.set(cx - hw - dp, cy - hh - dp, cx + hw + dp, cy + hh + dp);
        fill.setColor(alpha(0xFF071019, a)); c.drawRoundRect(rect, r + dp, r + dp, fill);
        rect.set(cx - hw + frame / 2, cy - hh + frame / 2, cx + hw - frame / 2, cy + hh - frame / 2);
        fill.setColor(alpha(mix(contrast ? NAVY : color, RED_LIT, p), a)); c.drawRoundRect(rect, r, r, fill);
        stroke.setPathEffect(null); stroke.setStrokeWidth(frame); stroke.setColor(alpha(contrast ? WHITE : mix(GOLD, GOLD_LIT, p), a)); c.drawRoundRect(rect, r, r, stroke);
        if (!contrast) {   // the twist
            stroke.setStrokeWidth(frame * 0.62f); stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(alpha(GOLD_DARK, a * (1 - 0.55f * p)));
            if (twist == null || twistFor != frame) { twist = new DashPathEffect(new float[] {frame * 0.7f, frame * 1.15f}, 0); twistFor = frame; }
            stroke.setPathEffect(twist); c.drawRoundRect(rect, r, r, stroke); stroke.setPathEffect(null); stroke.setStrokeCap(Paint.Cap.ROUND);
        }
        stroke.setStrokeWidth(dp); stroke.setColor(alpha(0xFF071019, a * 0.8f));
        rect.inset(frame / 2 + dp * 0.4f, frame / 2 + dp * 0.4f); c.drawRoundRect(rect, r * 0.7f, r * 0.7f, stroke);
    }
    private DashPathEffect twist; private float twistFor;

    private static int mix(int a, int b, float t) {
        return Color.rgb(Math.round(Color.red(a) + (Color.red(b) - Color.red(a)) * t), Math.round(Color.green(a) + (Color.green(b) - Color.green(a)) * t),
                Math.round(Color.blue(a) + (Color.blue(b) - Color.blue(a)) * t));
    }

    private void drawButton(Canvas c, TouchLayout.Item i, float a, float p) {
        final float k = 1 - 0.06f * p, hw = i.hw * k, hh = i.hh * k;
        final boolean start = i.id == TouchLayout.MAP && state == TouchLayout.UNKNOWN, face = TouchLayout.isFace(i.id);
        drawTile(c, i.cx, i.cy, hw, hh, i.id == TouchLayout.A || start ? RED : i.id == TouchLayout.SYSTEM ? NAVY : BLUE, a, p);
        final String letters = i.id == TouchLayout.A ? "A" : i.id == TouchLayout.B ? "B" : i.id == TouchLayout.X ? "X" : i.id == TouchLayout.Y ? "Y"
                : i.id == TouchLayout.L ? "L" : i.id == TouchLayout.R ? "R" : i.id == TouchLayout.MAP ? start ? "START" : "MAP" : null;
        if ((labels == LABEL_SNES || start) && letters != null) {
            text.setTextSize(Math.min(hh * 0.9f, hw * (letters.length() > 1 ? 0.42f : 0.9f))); text.setColor(alpha(WHITE, a));
            c.drawText(letters, i.cx, i.cy - (text.ascent() + text.descent()) / 2, text); return;
        }
        final String word = labels == LABEL_BOTH && face ? TouchLayout.label(i.id, state, ask) : "";
        final float s = Math.min(hw, hh) * (word.isEmpty() ? 0.5f : 0.36f), iy = word.isEmpty() ? i.cy : i.cy - hh * 0.2f;
        stroke.setPathEffect(null);
        drawIcon(c, i.id, i.cx + dp, iy + dp, s, alpha(0xFF071019, a * 0.7f));
        drawIcon(c, i.id, i.cx, iy, s, alpha(WHITE, a));
        if (!word.isEmpty()) {
            text.setTextSize(Math.max(10.5f * dp, hh * 0.31f)); final float wide = text.measureText(word);
            if (wide > hw * 1.56f) text.setTextSize(text.getTextSize() * hw * 1.56f / wide);
            text.setColor(alpha(0xFF071019, a * 0.7f)); c.drawText(word, i.cx + dp, i.cy + hh * 0.6f + dp, text);
            text.setColor(alpha(WHITE, a)); c.drawText(word, i.cx, i.cy + hh * 0.6f, text);
        }
    }

    /** Original line icons, drawn around (x, y) with half-size s. */
    private void drawIcon(Canvas c, int id, float x, float y, float s, int color) {
        stroke.setColor(color); stroke.setStrokeWidth(Math.max(1.8f * dp, s * 0.2f)); fill.setColor(color); path.reset();
        switch (id) {
            case TouchLayout.A:
                if (state == TouchLayout.FIELD) {                       // speech
                    rect.set(x - s, y - s * 0.85f, x + s, y + s * 0.45f); c.drawRoundRect(rect, s * 0.35f, s * 0.35f, stroke);
                    path.moveTo(x - s * 0.45f, y + s * 0.45f); path.lineTo(x - s * 0.5f, y + s); path.lineTo(x + s * 0.1f, y + s * 0.45f); c.drawPath(path, stroke);
                } else if (state == TouchLayout.DIALOGUE) {             // next page
                    path.moveTo(x - s * 0.8f, y - s * 0.4f); path.lineTo(x, y + s * 0.45f); path.lineTo(x + s * 0.8f, y - s * 0.4f); c.drawPath(path, stroke);
                } else { path.moveTo(x - s * 0.9f, y); path.lineTo(x - s * 0.25f, y + s * 0.65f); path.lineTo(x + s * 0.95f, y - s * 0.65f); c.drawPath(path, stroke); }
                break;
            case TouchLayout.B:
                if (state == TouchLayout.FIELD) {                       // boot trail
                    for (int k = 0; k < 2; k++) { final float o = (k - 0.5f) * s * 0.9f; path.moveTo(x + o - s * 0.35f, y - s * 0.7f); path.lineTo(x + o + s * 0.35f, y); path.lineTo(x + o - s * 0.35f, y + s * 0.7f); }
                    c.drawPath(path, stroke);
                } else {                                                // turn back
                    path.moveTo(x - s * 0.4f, y - s * 0.95f); path.lineTo(x - s * 0.95f, y - s * 0.4f); path.lineTo(x - s * 0.4f, y + s * 0.15f);
                    path.moveTo(x - s * 0.9f, y - s * 0.4f); path.lineTo(x + s * 0.35f, y - s * 0.4f); path.cubicTo(x + s * 1.15f, y - s * 0.4f, x + s * 1.15f, y + s * 0.75f, x + s * 0.35f, y + s * 0.75f); path.lineTo(x - s * 0.3f, y + s * 0.75f);
                    c.drawPath(path, stroke);
                }
                break;
            case TouchLayout.X:
                if (state == TouchLayout.STATES || state == TouchLayout.PANEL) {       // down into the tray; a cross elsewhere
                    if (state == TouchLayout.PANEL) { path.moveTo(x - s * 0.7f, y - s * 0.7f); path.lineTo(x + s * 0.7f, y + s * 0.7f); path.moveTo(x + s * 0.7f, y - s * 0.7f); path.lineTo(x - s * 0.7f, y + s * 0.7f); }
                    else { path.moveTo(x, y - s * 0.95f); path.lineTo(x, y + s * 0.3f); path.moveTo(x - s * 0.5f, y - s * 0.2f); path.lineTo(x, y + s * 0.3f); path.lineTo(x + s * 0.5f, y - s * 0.2f);
                        path.moveTo(x - s * 0.9f, y + s * 0.35f); path.lineTo(x - s * 0.9f, y + s * 0.9f); path.lineTo(x + s * 0.9f, y + s * 0.9f); path.lineTo(x + s * 0.9f, y + s * 0.35f); }
                    c.drawPath(path, stroke); break;
                }
                for (int k = -1; k <= 1; k++) { c.drawLine(x - s * 0.3f, y + k * s * 0.65f, x + s * 0.95f, y + k * s * 0.65f, stroke); c.drawCircle(x - s * 0.85f, y + k * s * 0.65f, s * 0.15f, fill); }
                break;
            case TouchLayout.Y:                                         // spark; a lens in the Field Guide
                if (state == TouchLayout.GUIDE) { c.drawCircle(x - s * 0.2f, y - s * 0.2f, s * 0.65f, stroke); c.drawLine(x + s * 0.28f, y + s * 0.28f, x + s * 0.9f, y + s * 0.9f, stroke); break; }
                path.moveTo(x, y - s); path.quadTo(x + s * 0.14f, y - s * 0.14f, x + s, y); path.quadTo(x + s * 0.14f, y + s * 0.14f, x, y + s);
                path.quadTo(x - s * 0.14f, y + s * 0.14f, x - s, y); path.quadTo(x - s * 0.14f, y - s * 0.14f, x, y - s); path.close(); c.drawPath(path, fill);
                break;
            case TouchLayout.L: case TouchLayout.R: {                   // party order
                final float d = id == TouchLayout.L ? -1 : 1;
                if (state != TouchLayout.GUIDE) { c.drawCircle(x - d * s * 0.95f, y, s * 0.27f, fill); c.drawCircle(x - d * s * 0.2f, y, s * 0.27f, fill); }
                path.moveTo(x + d * s * 0.45f, y - s * 0.6f); path.lineTo(x + d * s * 1.1f, y); path.lineTo(x + d * s * 0.45f, y + s * 0.6f); c.drawPath(path, stroke);
                break;
            }
            case TouchLayout.MAP:
                path.moveTo(x - s, y - s * 0.55f); path.lineTo(x - s * 0.33f, y - s * 0.85f); path.lineTo(x + s * 0.33f, y - s * 0.55f); path.lineTo(x + s, y - s * 0.85f);
                path.lineTo(x + s, y + s * 0.55f); path.lineTo(x + s * 0.33f, y + s * 0.85f); path.lineTo(x - s * 0.33f, y + s * 0.55f); path.lineTo(x - s, y + s * 0.85f); path.close();
                path.moveTo(x - s * 0.33f, y - s * 0.85f); path.lineTo(x - s * 0.33f, y + s * 0.55f); path.moveTo(x + s * 0.33f, y - s * 0.55f); path.lineTo(x + s * 0.33f, y + s * 0.85f);
                c.drawPath(path, stroke); break;
            case TouchLayout.FAST:
                for (int k = 0; k < 2; k++) { final float o = k * s * 0.95f; path.moveTo(x - s * 0.95f + o, y - s * 0.75f); path.lineTo(x + o, y); path.lineTo(x - s * 0.95f + o, y + s * 0.75f); path.close(); }
                c.drawPath(path, fill); break;
            default: for (int k = -1; k <= 1; k++) c.drawCircle(x + k * s * 1.05f, y, s * 0.26f, fill); break;
        }
    }

    private boolean drawPad(Canvas c, TouchLayout.Item i, float a, float ms) {
        final boolean on = padHeld();
        final float pf = padFade, rg = runGlow;
        padFade = toward(padFade, on ? 1 : 0, ms / 120); runGlow = toward(runGlow, running ? 1 : 0, ms / 120);
        if (!on && padFade == 0) { padCx = i.cx; padCy = i.cy; }
        if (editing) { padCx = i.cx; padCy = i.cy; }
        final float x = padCx, y = padCy, r = i.hw;
        fill.setColor(alpha(NAVY, a * (contrast ? 1 : 0.72f))); c.drawCircle(x, y, r, fill);
        stroke.setPathEffect(null); stroke.setStrokeWidth(5 * dp); stroke.setColor(alpha(0xFF071019, a)); c.drawCircle(x, y, r - 1.5f * dp, stroke);
        stroke.setStrokeWidth(3 * dp); stroke.setColor(alpha(contrast ? WHITE : mix(SILVER, GOLD_LIT, runGlow), a)); c.drawCircle(x, y, r - 1.5f * dp, stroke);
        if (runGlow > 0) { stroke.setStrokeWidth(4 * dp); stroke.setColor(alpha(GOLD_LIT, a * runGlow * 0.5f)); c.drawCircle(x, y, r + 5 * dp, stroke); }
        final int[] dirs = {TouchLayout.UP, TouchLayout.RIGHT, TouchLayout.DOWN, TouchLayout.LEFT};
        for (int k = 0; k < 4; k++) {
            final boolean lit = padDir == dirs[k];
            c.save(); c.rotate(90 * k, x, y);
            if (lit) {
                path.reset(); rect.set(x - r + 5 * dp, y - r + 5 * dp, x + r - 5 * dp, y + r - 5 * dp);
                path.moveTo(x, y); path.arcTo(rect, -132, 84); path.close(); fill.setColor(alpha(GLOW, a * 0.55f)); c.drawPath(path, fill);
            }
            path.reset(); final float t = y - r * 0.8f, w = r * 0.17f;
            path.moveTo(x, t); path.lineTo(x + w, t + w * 1.15f); path.lineTo(x - w, t + w * 1.15f); path.close();
            fill.setColor(alpha(lit ? WHITE : SILVER, a)); c.drawPath(path, fill); c.restore();
        }
        final float kx = x + knobX, ky = y + knobY, kr = r * 0.36f;
        fill.setColor(alpha(0xFF071019, a)); c.drawCircle(kx, ky, kr + 1.5f * dp, fill);
        fill.setColor(alpha(contrast ? WHITE : mix(BLUE, 0xFF2963E7, padFade), a)); c.drawCircle(kx, ky, kr, fill);
        stroke.setStrokeWidth(2.4f * dp); stroke.setColor(alpha(mix(GOLD, GOLD_LIT, padFade), a)); c.drawCircle(kx, ky, kr - dp, stroke);
        return pf != padFade || rg != runGlow;
    }

    /** A window in the game's style: navy, silver rim. */
    private void window(Canvas c, RectF r, float radius) {
        fill.setColor(0xFF071019); c.drawRoundRect(r.left - 2 * dp, r.top - 2 * dp, r.right + 2 * dp, r.bottom + 2 * dp, radius + 2 * dp, radius + 2 * dp, fill);
        fill.setColor(NAVY); c.drawRoundRect(r, radius, radius, fill);
        stroke.setPathEffect(null); stroke.setStrokeWidth(3.4f * dp); stroke.setColor(0xFF5A6675); c.drawRoundRect(r, radius, radius, stroke);
        stroke.setStrokeWidth(1.3f * dp); stroke.setColor(0xFFE7E7E7); c.drawRoundRect(r, radius, radius, stroke);
    }

    private void drawPanel(Canvas c) {
        fill.setColor(0xA8050B12); c.drawRect(0, 0, getWidth(), getHeight(), fill);
        window(c, panelRect, 14 * dp);
        text.setTextAlign(Paint.Align.LEFT); text.setTextSize(17 * dp); text.setColor(GOLD_LIT);
        c.drawText(options ? "Touch controls" : "Paused", panelRect.left + 18 * dp, panelRect.top + 31 * dp, text);
        for (Row r : rows) {
            fill.setColor(r.pressed ? RED_LIT : r.strong ? RED : BLUE); c.drawRoundRect(r.r, 9 * dp, 9 * dp, fill);
            stroke.setStrokeWidth(1.8f * dp); stroke.setColor(r.pressed ? GOLD_LIT : GOLD); c.drawRoundRect(r.r, 9 * dp, 9 * dp, stroke);
            text.setTextSize(15 * dp); text.setColor(WHITE); text.setTextAlign(Paint.Align.LEFT);
            final float ty = r.r.centerY() - (text.ascent() + text.descent()) / 2;
            c.drawText(r.title, r.r.left + 14 * dp, ty, text);
            if (r.value != null) { text.setTextAlign(Paint.Align.RIGHT); text.setColor(GOLD_LIT); c.drawText(r.value, r.r.right - 14 * dp, ty, text); }
        }
        text.setTextAlign(Paint.Align.CENTER);
    }

    private void bar(Canvas c, RectF r, String label, int color) {
        fill.setColor(color); c.drawRoundRect(r, 9 * dp, 9 * dp, fill); stroke.setPathEffect(null); stroke.setStrokeWidth(1.8f * dp); stroke.setColor(GOLD); c.drawRoundRect(r, 9 * dp, 9 * dp, stroke);
        text.setTextSize(14 * dp); text.setColor(WHITE); c.drawText(label, r.centerX(), r.centerY() - (text.ascent() + text.descent()) / 2, text);
    }

    private void drawEditor(Canvas c) {
        if (selected != null) {
            stroke.setPathEffect(null); stroke.setStrokeWidth(2.5f * dp); stroke.setColor(WHITE);
            rect.set(selected.cx - selected.hw - 7 * dp, selected.cy - selected.hh - 7 * dp, selected.cx + selected.hw + 7 * dp, selected.cy + selected.hh + 7 * dp);
            c.drawRoundRect(rect, 14 * dp, 14 * dp, stroke);
        }
        final float w = Math.min(getWidth() - 24 * dp, 400 * dp), h = 98 * dp, x = (getWidth() - w) / 2;
        final float y = layout.form == TouchLayout.PORTRAIT ? insetT + 24 * dp : getHeight() * 0.42f - h / 2;
        final RectF box = new RectF(x, y, x + w, y + h);
        window(c, box, 12 * dp);
        text.setTextSize(13.5f * dp); text.setColor(WHITE);
        c.drawText(selected == null ? "Drag a button to move it" : TouchLayout.NAMES[selected.id] + "  " + Math.round(selected.scale * 100) + "%   drag to move, pinch to resize", getWidth() / 2f, y + 26 * dp, text);
        final float bw = (w - 24 * dp - 4 * 6 * dp) / 5, by = y + 42 * dp; float bx = x + 12 * dp;
        for (RectF r : new RectF[] {barLess, barMore, barHide, barReset, barDone}) { r.set(bx, by, bx + bw, by + 44 * dp); bx += bw + 6 * dp; }
        bar(c, barLess, "Smaller", BLUE); bar(c, barMore, "Bigger", BLUE);
        bar(c, barHide, selected != null && selected.hidden ? "Show" : "Hide", selected != null && TouchLayout.canHide(selected.id) ? BLUE : 0xFF2A3540);
        bar(c, barReset, "Reset", BLUE); bar(c, barDone, "Done", RED);
    }
}
