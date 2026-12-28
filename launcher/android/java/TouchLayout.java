package org.breathoffire.companion;

/**
 * Where the touch buttons sit and which finger presses what. No Android classes, so tests/TouchLayoutTest.java runs on
 * any JVM. Positions are button centres in dp, measured from the safe area's edges (cutouts and system bars excluded).
 */
final class TouchLayout {
    static final int PAD = 0, A = 1, B = 2, X = 3, Y = 4, L = 5, R = 6, MAP = 7, FAST = 8, SYSTEM = 9, COUNT = 10;
    /** SNES pad word, as the game reads it: B Y Select Start Up Down Left Right A X L R from bit 0. */
    static final int SNES_B = 1, SNES_Y = 2, SNES_SELECT = 4, SNES_START = 8, UP = 0x10, DOWN = 0x20, LEFT = 0x40, RIGHT = 0x80,
            SNES_A = 0x100, SNES_X = 0x200, SNES_L = 0x400, SNES_R = 0x800;
    static final int UNKNOWN = 0, FIELD = 1, DIALOGUE = 2, MENU = 3, BATTLE = 4, PANEL = 5, STATES = 6, GUIDE = 7;
    static final int LANDSCAPE = 0, PORTRAIT = 1, TABLET = 2;
    static final String[] FORM_KEYS = {"landscape", "portrait", "tablet"};
    static final String[] NAMES = {"Direction pad", "Confirm", "Cancel", "Menu", "Action", "Party back", "Party forward", "Map",
            "Fast forward", "System"};

    static final class Item {
        final int id;
        float w, h;            // dp at scale 1
        float x, y;            // dp from the anchored edges
        boolean right, bottom, centre;
        float scale = 1;
        boolean hidden;
        float cx, cy, hw, hh;  // px, after place()
        Item(int id) { this.id = id; }
        void set(float w, float h, float x, float y, boolean right, boolean bottom, boolean centre) {
            this.w = w; this.h = h; this.x = x; this.y = y; this.right = right; this.bottom = bottom; this.centre = centre;
            scale = 1; hidden = false;
        }
    }

    final Item[] items = new Item[COUNT];
    int form;
    boolean mirrored;
    float userScale = 1;
    private float density = 1, left, top, right, bottom;

    TouchLayout() { for (int i = 0; i < COUNT; i++) items[i] = new Item(i); }

    static int formFor(float widthDp, float heightDp) {
        if (heightDp > widthDp) return PORTRAIT;
        return Math.min(widthDp, heightDp) >= 600 ? TABLET : LANDSCAPE;
    }

    void defaults(int form) {
        this.form = form;
        if (form == PORTRAIT) {
            items[PAD].set(140, 140, 92, 176, false, true, false);
            items[A].set(78, 78, 60, 176, true, true, false);
            items[B].set(62, 62, 142, 138, true, true, false);
            items[Y].set(58, 58, 142, 214, true, true, false);
            items[X].set(58, 58, 60, 262, true, true, false);
            items[L].set(64, 42, 52, 330, false, true, false);
            items[MAP].set(58, 42, 124, 330, false, true, false);
            items[FAST].set(58, 42, 124, 330, true, true, false);
            items[R].set(64, 42, 52, 330, true, true, false);
            items[SYSTEM].set(64, 34, 0, 40, false, true, true);
            return;
        }
        final float lift = form == TABLET ? 90 : 0, k = form == TABLET ? 1.2f : 1;
        items[PAD].set(136 * k, 136 * k, 100 * k, 96 * k + lift, false, true, false);
        items[A].set(76 * k, 76 * k, 72 * k, 80 * k + lift, true, true, false);
        items[B].set(60 * k, 60 * k, 154 * k, 56 * k + lift, true, true, false);
        items[Y].set(56 * k, 56 * k, 146 * k, 130 * k + lift, true, true, false);
        items[X].set(56 * k, 56 * k, 72 * k, 158 * k + lift, true, true, false);
        items[L].set(64 * k, 40 * k, 48 * k, 34 * k, false, false, false);
        items[MAP].set(56 * k, 40 * k, 120 * k, 34 * k, false, false, false);
        items[R].set(64 * k, 40 * k, 48 * k, 34 * k, true, false, false);
        items[FAST].set(56 * k, 40 * k, 120 * k, 34 * k, true, false, false);
        items[SYSTEM].set(56 * k, 30 * k, 0, 22 * k, false, false, true);
    }

    /** Turns dp positions into pixels inside the safe area. */
    void place(float density, float left, float top, float right, float bottom) {
        this.density = density; this.left = left; this.top = top; this.right = right; this.bottom = bottom;
        final float heightDp = (bottom - top) / density, widthDp = (right - left) / density;
        final float fit = form == PORTRAIT ? Math.min(1, Math.min(heightDp / 700, widthDp / 340)) : Math.min(1, heightDp / 330);
        for (Item i : items) {
            final float s = density * fit;
            i.hw = i.w * i.scale * userScale * s / 2; i.hh = i.h * i.scale * userScale * s / 2;
            final boolean fromRight = i.right != mirrored;
            i.cx = i.centre ? (left + right) / 2 + (mirrored ? -i.x : i.x) * s : fromRight ? right - i.x * s : left + i.x * s;
            i.cy = i.bottom ? bottom - i.y * s : top + i.y * s;
            i.cx = clamp(i.cx, left + i.hw, right - i.hw); i.cy = clamp(i.cy, top + i.hh, bottom - i.hh);
        }
    }

    /** The editor's drag: a new centre in pixels, stored back as dp from the same edges, snapped to 4 dp. */
    void moveTo(Item i, float px, float py) {
        final float heightDp = (bottom - top) / density, widthDp = (right - left) / density;
        final float fit = form == PORTRAIT ? Math.min(1, Math.min(heightDp / 700, widthDp / 340)) : Math.min(1, heightDp / 330);
        final float s = density * fit;
        px = clamp(px, left + i.hw, right - i.hw); py = clamp(py, top + i.hh, bottom - i.hh);
        final boolean fromRight = i.right != mirrored;
        float x = i.centre ? (px - (left + right) / 2) / s * (mirrored ? -1 : 1) : fromRight ? (right - px) / s : (px - left) / s;
        float y = i.bottom ? (bottom - py) / s : (py - top) / s;
        i.x = Math.round(x / 4) * 4; i.y = Math.round(y / 4) * 4;
        place(density, left, top, right, bottom);
    }

    static float clamp(float v, float lo, float hi) { return hi < lo ? (lo + hi) / 2 : Math.max(lo, Math.min(hi, v)); }

    /** Buttons that do something right now. Unknown screens (title, naming, cutscenes) keep every button. */
    static boolean shownIn(int id, int state) {
        switch (state) {
            case DIALOGUE: return id == PAD || id == A || id == B || id == FAST || id == SYSTEM;
            case MENU: return id == PAD || id == A || id == B || id == X || id == L || id == R || id == SYSTEM;
            case BATTLE: return id == PAD || id == A || id == B || id == L || id == R || id == FAST || id == SYSTEM;
            case PANEL: return id == PAD || id == A || id == B || id == X || id == L || id == R;      // X: takes a button away under Controls
            case STATES: return id == PAD || id == A || id == B || id == X;                          // the save-state list: A loads, X saves
            case GUIDE: return id == PAD || id == B || id == Y || id == L || id == R;                 // the Field Guide: Y zooms, L and R turn the page
            default: return true;
        }
    }

    /** A player may hide the Map button, but never START: without it the title cannot be left. */
    static boolean visible(Item i, int state) { return (!i.hidden || i.id == MAP && state == UNKNOWN) && shownIn(i.id, state); }

    /** The save-state list asks before it loads or overwrites: ask is the button to press again (A or X), 0 for none. */
    static String label(int id, int state, int ask) {
        if (state == STATES && ask != 0) { if (id == ask) return "Sure?"; if (id == B) return "Cancel"; }
        return label(id, state);
    }

    static String label(int id, int state) {
        switch (id) {
            case A: return state == DIALOGUE ? "Next" : state == FIELD ? "Talk" : state == UNKNOWN ? "OK" : state == STATES ? "Load" : "Select";
            case B: return state == FIELD ? "Run" : "Back";
            case X: return state == STATES ? "Save" : state == PANEL ? "X" : "Menu";
            case Y: return state == GUIDE ? "Zoom" : "Action";
            case MAP: return state == UNKNOWN ? "START" : "Map";
            default: return "";
        }
    }

    /** The title and the opening take Start there. In the field the button opens the Field Guide's map, which is no SNES button. */
    static int bits(int id, int state) {
        switch (id) {
            case A: return SNES_A; case B: return SNES_B; case X: return SNES_X; case Y: return SNES_Y;
            case L: return SNES_L; case R: return SNES_R; case MAP: return state == UNKNOWN ? SNES_START : 0; default: return 0;
        }
    }

    static boolean isFace(int id) { return id == A || id == B || id == X || id == Y; }

    /** The button under a finger: up to 12 dp outside the drawing, never smaller than 48 dp, nearest centre on a tie. */
    Item hit(float px, float py, int state) {
        Item best = null; float bestD = Float.MAX_VALUE;
        final float reach = 12 * density, min = 24 * density;
        for (Item i : items) {
            if (i.id == PAD || !visible(i, state)) continue;
            final float dx = Math.abs(px - i.cx), dy = Math.abs(py - i.cy);
            if (dx > Math.max(min, i.hw + reach) || dy > Math.max(min, i.hh + reach)) continue;
            final float nx = dx / i.hw, ny = dy / i.hh, d = nx * nx + ny * ny;
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }

    /** Where a new thumb starts the floating pad: its own side, below the top quarter. In portrait, only the deck. */
    boolean inPadZone(float px, float py, float deckTop) {
        final Item p = items[PAD];
        if (Math.abs(px - p.cx) <= p.hw * 1.15f && Math.abs(py - p.cy) <= p.hh * 1.15f) return true;
        final float w = right - left, h = bottom - top;
        final boolean onRight = p.right != mirrored;
        final float side = onRight ? right - px : px - left;
        if (form == PORTRAIT) return side >= 0 && side < w * 0.5f && py > Math.max(deckTop, p.cy - p.hh * 1.8f);
        return side >= -left && side < w * 0.36f && py > top + h * 0.28f;
    }

    /** A floating centre that always leaves the thumb room to push in every direction. */
    float padX(float px, float room) { return clamp(px, left + room, right - room); }
    float padY(float py, float room) { return clamp(py, top + room, bottom - room); }

    /** Four directions: Breath of Fire walks and moves its cursors on a grid. 8 degrees of resistance at the borders. */
    static int direction(float dx, float dy, float dead, int current) {
        if (dx * dx + dy * dy < dead * dead) return 0;
        final double angle = Math.toDegrees(Math.atan2(dy, dx));   // 0 right, 90 down
        final double[] centres = {0, 90, 180, -90};
        final int[] dirs = {RIGHT, DOWN, LEFT, UP};
        int best = 0; double bestGap = 999, currentGap = 999;
        for (int k = 0; k < 4; k++) {
            double gap = Math.abs(angle - centres[k]); if (gap > 180) gap = 360 - gap;
            if (dirs[k] == current) currentGap = gap;
            if (gap < bestGap) { bestGap = gap; best = dirs[k]; }
        }
        return current != 0 && currentGap <= 45 + 8 ? current : best;
    }

    String encode() {
        final StringBuilder s = new StringBuilder("1");
        for (Item i : items) s.append(';').append(i.x).append(',').append(i.y).append(',').append(i.scale).append(',').append(i.hidden ? 1 : 0);
        return s.toString();
    }

    /** False, with the defaults kept, for anything that is not a complete saved layout. */
    boolean decode(String text) {
        if (text == null) return false;
        final String[] parts = text.split(";");
        if (parts.length != COUNT + 1 || !parts[0].equals("1")) return false;
        final float[][] v = new float[COUNT][4];
        try {
            for (int k = 0; k < COUNT; k++) {
                final String[] f = parts[k + 1].split(",");
                if (f.length != 4) return false;
                for (int j = 0; j < 4; j++) { v[k][j] = Float.parseFloat(f[j]); if (Float.isNaN(v[k][j]) || Math.abs(v[k][j]) > 4000) return false; }
            }
        } catch (NumberFormatException e) { return false; }
        for (int k = 0; k < COUNT; k++) {
            items[k].x = v[k][0]; items[k].y = v[k][1]; items[k].scale = clamp(v[k][2], 0.7f, 1.6f);
            items[k].hidden = v[k][3] != 0 && canHide(k);
        }
        return true;
    }

    static boolean canHide(int id) { return id != PAD && id != A && id != SYSTEM; }
}
