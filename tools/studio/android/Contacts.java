package com.flynncomm.fcmcpux.studio;

import java.util.ArrayDeque;

/** UI thread only. Retain short taps between local frames or USB replies. */
public final class Contacts {
    public static final int CANCEL = Integer.MAX_VALUE;
    private final ArrayDeque<Integer> edges = new ArrayDeque<>(16);
    private int current;
    private boolean dropped;

    public boolean pending() { return !edges.isEmpty(); }
    public int sample() { return pending() ? edges.removeFirst() : current; }

    public void clear() {
        edges.clear();
        dropped = false;
        current = 0;
    }

    public void cancel() {
        dropped = false;
        if (current >= 0) return;
        // An unsampled press can be withdrawn. A delivered one must be cancelled.
        if (pending()) edges.removeLast();
        else edges.add(CANCEL);
        current = 0;
    }

    public void set(int x, int y, boolean down) {
        if (dropped) {
            dropped = down;
            return;
        }
        // The adaptive view uses a signed 15-bit x. Bit 31 belongs to down.
        int next = (down ? 0x80000000 : 0) | ((x & 0x7fff)<<16) | y;
        if ((next ^ current) < 0) {
            // Reserve both edges before admitting a new gesture.
            if (down && edges.size() > 14) {
                dropped = true;
                return;
            }
            edges.add(next);
        }
        current = next;
    }
}
