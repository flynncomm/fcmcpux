#include "fcmcpux.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef NDEBUG
#error "The tests require assertions"
#endif

static size_t layouts, comparisons;

static void check_layout(FcmUi *ui, int width, int height)
{
    const FcmLayout *l = fcm_layout(ui, width, height);
    assert(l && l->width == width && l->height == height);
    assert(fcm_layout(ui, width, height) == l);
    for (int i = 0; i < FCM_PANEL_COUNT; ++i) {
        FcmRect r = l->panels[i];
        assert(r.x > 0 && r.y > 0 && r.width > 0 && r.height > 0);
        int right = r.x + r.width, bottom = r.y + r.height;
        assert(right < width && bottom < height);
        assert(fcm_panel_at(l, r.x, r.y) == i);
        assert(fcm_panel_at(l, right - 1, bottom - 1) == i);
        assert(fcm_panel_at(l, r.x + r.width / 2, r.y + r.height / 2) == i);
        assert(fcm_panel_at(l, right, r.y) == FCM_NONE);
        assert(fcm_panel_at(l, r.x, bottom) == FCM_NONE);
        for (int j = 0; j < i; ++j) {
            FcmRect s = l->panels[j];
            assert(right < s.x || s.x + s.width < r.x ||
                   bottom < s.y || s.y + s.height < r.y);
        }
    }
    const FcmRect *p = l->panels;
    assert(p[FCM_SYSTEM].x < p[FCM_TERMINAL].x);
    assert(p[FCM_TERMINAL].x < p[FCM_NETWORK].x);
    assert(p[FCM_TERMINAL].width > width / 2);
    assert(p[FCM_TERMINAL].y < p[FCM_FILES].y);
    assert(p[FCM_FILES].x < p[FCM_KEYBOARD].x);
    assert(fcm_panel_at(l, -1, 0) == FCM_NONE);
    assert(fcm_panel_at(l, width, height) == FCM_NONE);
    ++layouts;
}

static void test_layouts(void)
{
    assert(!fcm_layout(NULL, 640, 480));
    assert(fcm_panel_at(NULL, 0, 0) == FCM_NONE);
    FcmLayout large = {.width=INT_MAX, .height=INT_MAX,
                       .panels={[FCM_FILES]={INT_MAX-2, INT_MAX-2, 8, 8}}};
    assert(fcm_panel_at(&large, INT_MAX-1, INT_MAX-1) == FCM_FILES);
    FcmUi *a = fcm_create(), *b = fcm_create();
    assert(a && b);
    check_layout(a, 1920, 1173);
    const FcmLayout *stable = fcm_layout(a, 1920, 1173);
    assert(!fcm_layout(a, 319, 480) && !fcm_layout(a, 320, 199));
    assert(!fcm_layout(a, INT_MAX, 200) && !fcm_layout(a, 320, INT_MIN));
    for (int w = 320; w <= 4096; ++w)
        check_layout(b, w, 200 + (w * 37) % 2000);
    check_layout(b, 320, 200);
    check_layout(b, 1200, 750);
    check_layout(b, 32768, 32768);
    check_layout(b, 320, 32768);
    check_layout(b, 32768, 200);
    fcm_destroy(b);
    assert(stable->width == 1920 && stable->height == 1173);
    check_layout(a, 750, 1200);
    fcm_destroy(a);
    fcm_destroy(NULL);
}

static void check_span(const uint32_t *a, const uint32_t *b, size_t n,
                       size_t first, size_t end)
{
    FcmSpan span = fcm_changed_span(a, b, n);
    assert(span.first == first && span.end == end);
    ++comparisons;
}

static void test_rows(void)
{
    check_span(NULL, NULL, 0, 0, 0);
    for (size_t n = 1; n <= 161; ++n) {
        /* Vary both alignment and tail length. Exact allocation ends expose
         * speculative overreads when this test runs under AddressSanitizer. */
        size_t offset = n % 4;
        uint32_t *a = calloc(n, sizeof(*a)), *storage = calloc(n + offset, sizeof(*a));
        assert(a && storage);
        uint32_t *b = storage + offset;
        check_span(a, b, n, 0, 0);
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i; j < n; ++j) {
                b[i] = UINT32_C(0x80000000);
                b[j] |= 1;
                check_span(a, b, n, i, j + 1);
                b[i] = 0;
                b[j] = 0;
            }
        }
        for (size_t i = 0; i < n; ++i) b[i] = (uint32_t)i + 1;
        check_span(a, b, n, 0, n);
        check_span(b, b, n, 0, 0);
        free(storage);
        free(a);
    }
}

int main(void)
{
    test_layouts();
    test_rows();
    printf("PASS: %zu layouts, %zu row comparisons\n", layouts, comparisons);
    return 0;
}
