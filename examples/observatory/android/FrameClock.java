package com.flynncomm.fcmcpux.observatory;

/** Local rendering uses Choreographer timestamps, including time spent idle. */
final class FrameClock {
    private static final long ACTIVE_NS = 750_000_000L;
    private long last, activeUntil;

    void reset() {
        last = activeUntil = 0;
    }

    boolean due(long now) {
        return last == 0 || now - last >= 15_000_000L;
    }

    float advance(long now, boolean touching) {
        if (last == 0 || touching) activeUntil = now + ACTIVE_NS;
        float seconds = last == 0 ? 0 : (now - last) * 1e-9f;
        last = now;
        return seconds;
    }

    long delayMillis(boolean reused) {
        if (!reused) activeUntil = last + ACTIVE_NS;
        // Keep UTC and scheduled weather retries current between wake-ups.
        return last > activeUntil ? 500 : 0;
    }
}
