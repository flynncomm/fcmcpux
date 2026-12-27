package com.flynncomm.fcmcpux.observatory;

/** Local rendering uses Choreographer timestamps, including time spent idle. */
final class FrameClock {
    private static final long ACTIVE_NS = 750_000_000L;
    private static final long TOUCH_GRACE_NS = 250_000_000L;
    private long last, activeUntil, directUntil;

    void reset() {
        last = activeUntil = directUntil = 0;
    }

    boolean due(long now) {
        return last == 0 || now - last >= 15_000_000L;
    }

    boolean paced(long now, boolean touching) {
        // Show the first frame after a reset or idle wake-up immediately.
        return last != 0 && now <= activeUntil && !touching && now > directUntil;
    }

    boolean onBeat(long now, float refreshRate) {
        int hz = Math.round(refreshRate);
        if (hz < 30 || hz > 240) hz = 60;
        int slots = Math.round(hz / 30f);
        // Choreographer timestamps land on refresh boundaries. Accept the
        // nearest whole refresh and rebase on the actual draw after a miss.
        return (now - last) * hz >= (2L * slots - 1) * 500_000_000L;
    }

    float advance(long now, boolean touching) {
        if (last == 0 || touching) activeUntil = now + ACTIVE_NS;
        if (touching) directUntil = now + TOUCH_GRACE_NS;
        float seconds = last == 0 ? 0 : (now - last) * 1e-9f;
        last = now;
        return seconds;
    }

    long delayMillis(boolean reused) {
        if (!reused) activeUntil = last + ACTIVE_NS;
        // Keep UTC and scheduled weather retries current between wake-ups.
        return last > activeUntil ? 500 : 0;
    }

    // A retained ground track needs the next UTC second. Input and completed
    // downloads interrupt this delay. Never delay a pending touch or animation.
    static long untilSecond(long sampledSeconds, long nowMillis) {
        return Math.max(0, Math.min(1000, (sampledSeconds+1)*1000-nowMillis));
    }
}
