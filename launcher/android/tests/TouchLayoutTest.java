package org.breathoffire.companion;

/** java -ea, no framework: every size a phone or tablet can be, plus the pad's directions and the saved format. */
public final class TouchLayoutTest {
    static int checks;
    static void check(boolean ok, String what) { checks++; if (!ok) throw new AssertionError(what); }
    public static void main(String[] a) {
        final int[][] sizes = {{640, 320}, {800, 360}, {915, 412}, {960, 432}, {1280, 800}, {1024, 768}, {320, 568}, {360, 800}, {412, 915}, {600, 960}};
        for (int[] z : sizes) for (int flip = 0; flip < 2; flip++) for (float size : new float[] {0.8f, 1, 1.3f}) {
            final TouchLayout t = new TouchLayout(); final int form = TouchLayout.formFor(z[0], z[1]); final String at = z[0] + "x" + z[1] + " size " + size;
            t.defaults(form); t.mirrored = flip == 1; t.userScale = size; t.place(1, 12, 2, z[0] - 12, z[1] - 10);
            for (TouchLayout.Item i : t.items) {
                check(i.cx - i.hw >= 11.9f && i.cx + i.hw <= z[0] - 11.9f && i.cy - i.hh >= 1.9f && i.cy + i.hh <= z[1] - 9.9f, at + ": " + TouchLayout.NAMES[i.id] + " leaves the screen");
                if (i.id != TouchLayout.PAD) check(t.hit(i.cx, i.cy, TouchLayout.UNKNOWN) == i, at + ": the middle of " + TouchLayout.NAMES[i.id] + " is another button");
                if (size > 1) continue;
                for (TouchLayout.Item j : t.items) if (j.id > i.id)
                    check(Math.abs(i.cx - j.cx) >= i.hw + j.hw - 0.5f || Math.abs(i.cy - j.cy) >= i.hh + j.hh - 0.5f, at + ": " + TouchLayout.NAMES[i.id] + " overlaps " + TouchLayout.NAMES[j.id]);
            }
            final String saved = t.encode(); final TouchLayout u = new TouchLayout(); u.defaults(form); check(u.decode(saved) && u.encode().equals(saved), "round trip");
            final TouchLayout.Item b = t.items[TouchLayout.B]; final float bx = b.cx - 30, by = b.cy - 20; t.moveTo(b, bx, by);
            check(Math.abs(b.cx - bx) <= 2.6f && Math.abs(b.cy - by) <= 2.6f, at + ": a dragged button lands where it was dropped");
        }
        final TouchLayout t = new TouchLayout(); t.defaults(0);
        for (String bad : new String[] {null, "", "1", "2;0,0,1,0", "1;a,b,c,d", t.encode().replace("1.0", "NaN")}) check(!t.decode(bad), "accepted a broken layout: " + bad);
        check(TouchLayout.direction(50, 5, 10, 0) == TouchLayout.RIGHT && TouchLayout.direction(-50, 5, 10, 0) == TouchLayout.LEFT, "left and right");
        check(TouchLayout.direction(5, 50, 10, 0) == TouchLayout.DOWN && TouchLayout.direction(5, -50, 10, 0) == TouchLayout.UP, "up and down");
        check(TouchLayout.direction(3, 3, 10, TouchLayout.UP) == 0, "dead zone");
        check(TouchLayout.direction(50, 55, 10, TouchLayout.RIGHT) == TouchLayout.RIGHT && TouchLayout.direction(50, 80, 10, TouchLayout.RIGHT) == TouchLayout.DOWN, "resistance at the border");
        check(!TouchLayout.shownIn(TouchLayout.X, TouchLayout.BATTLE) && TouchLayout.shownIn(TouchLayout.X, TouchLayout.UNKNOWN), "buttons per screen");
        check(TouchLayout.bits(TouchLayout.MAP, TouchLayout.UNKNOWN) == TouchLayout.SNES_START && TouchLayout.bits(TouchLayout.MAP, TouchLayout.FIELD) == 0, "START on the title, no SNES button for the map in the field");
        check(TouchLayout.shownIn(TouchLayout.X, TouchLayout.STATES) && TouchLayout.shownIn(TouchLayout.A, TouchLayout.STATES) && TouchLayout.label(TouchLayout.X, TouchLayout.STATES).equals("Save")
                && TouchLayout.label(TouchLayout.A, TouchLayout.STATES).equals("Load"), "the save-state list keeps Load and Save");
        check(!TouchLayout.shownIn(TouchLayout.A, TouchLayout.GUIDE) && !TouchLayout.shownIn(TouchLayout.MAP, TouchLayout.GUIDE) && TouchLayout.label(TouchLayout.B, TouchLayout.GUIDE).equals("Back")
                && TouchLayout.label(TouchLayout.Y, TouchLayout.GUIDE).equals("Zoom") && TouchLayout.shownIn(TouchLayout.L, TouchLayout.GUIDE), "the Field Guide has its own buttons");
        check(TouchLayout.label(TouchLayout.X, TouchLayout.STATES, TouchLayout.X).equals("Sure?") && TouchLayout.label(TouchLayout.A, TouchLayout.STATES, TouchLayout.X).equals("Load")
                && TouchLayout.label(TouchLayout.B, TouchLayout.STATES, TouchLayout.A).equals("Cancel") && TouchLayout.label(TouchLayout.A, TouchLayout.STATES, 0).equals("Load"), "the button to press again says so");
        final TouchLayout.Item map = t.items[TouchLayout.MAP]; t.place(1, 0, 0, 915, 412); map.hidden = true;
        check(t.hit(map.cx, map.cy, TouchLayout.UNKNOWN) == map && t.hit(map.cx, map.cy, TouchLayout.FIELD) != map, "a hidden Map button still gives START on the title");
        System.out.println("TouchLayout: " + checks + " checks passed");
    }
}
