package com.flynncomm.fcmcpux.observatory;

/** Window and RGB565 buffer sizes may differ. Match app.h's centered grid
 * and keep the same touch coordinates across a fold or quality change. */
final class Viewport {
    static final int AUTO = 0, FULL = 1, ECONOMY = 2;
    final int width, height, bufferWidth, bufferHeight, shift;
    private final int origin;

    Viewport(int w, int h, int left, int right, int cutY, int mode, boolean constrained) {
        // The controls span x=40..1160. Shift by up to 20 logical units
        // before reducing height for a large camera or a narrow window.
        int fit = Math.min(w * 540 / 1170, (w - left - right) * 540 / 1120);
        fit = Math.min(fit, (w - 2 * Math.max(left, right)) * 540 / 1080);
        height = Math.max(1, Math.min(h - 2 * cutY, fit));
        width = Math.min(w, height * 1440 / 540);
        int cap = mode == ECONOMY || (mode == AUTO && constrained) ? 720 : 1440;
        bufferHeight = Math.max(540, Math.min(height, cap));
        bufferWidth = Math.round(Math.max(1170/540f, Math.min(1440/540f, width/(float)height))
                                 * bufferHeight);
        int center = (bufferWidth - (1200 * bufferHeight + 270) / 540) / 2;
        int margin = (w - width) / 2;
        int l = Math.round((left - margin) * (float)bufferWidth / width) - center - Math.round(40*bufferHeight/540f);
        int r = bufferWidth - Math.round((right - margin) * (float)bufferWidth / width) - center
                - Math.round(1160*bufferHeight/540f);
        int max = Math.round(20*bufferHeight/540f);
        shift = Math.max(-max, Math.min(max, l > 0 ? l : Math.min(r, 0)));
        origin = center + shift;
    }

    int x(float pixel) {
        int x = (int)Math.floor((pixel * bufferWidth / width - origin) * 540 / bufferHeight);
        return Math.max(-142, Math.min(1341, x));
    }

    int y(float pixel) {
        return Math.max(0, Math.min(539, (int)(pixel * 540 / height)));
    }
}
