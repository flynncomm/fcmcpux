/* Isolated CPU timings for the changed-span routine, excluding rendering. */
#define _POSIX_C_SOURCE 200809L
#include "fcmcpux.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { COLS = 145, ROWS = 33, GRIDS = 4000, SAMPLES = 9 };
static uint32_t previous[ROWS][COLS], current[ROWS][COLS];

static uint64_t now(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time)) exit(1);
    return (uint64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

static int order(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static int measure(const char *name, size_t expected)
{
    uint64_t samples[SAMPLES];
    for (int s = -1; s < SAMPLES; ++s) {
        size_t cells = 0;
        uint64_t start = now();
        for (int i = 0; i < GRIDS; ++i) {
            for (int row = 0; row < ROWS; ++row) {
                FcmSpan span = fcm_changed_span(previous[row], current[row], COLS);
                cells += span.end - span.first;
            }
        }
        uint64_t elapsed = now() - start;
        if (cells != expected * GRIDS) return 1;
        if (s >= 0) samples[s] = elapsed;
    }
    printf("%s: %zu cells/grid, sample totals (ns):", name, expected);
    for (int s = 0; s < SAMPLES; ++s) printf(" %" PRIu64, samples[s]);
    qsort(samples, SAMPLES, sizeof(samples[0]), order);
    printf("; median %.2f ns/grid\n", (double)samples[SAMPLES / 2] / GRIDS);
    return 0;
}

int main(void)
{
    printf("%d x %d, %d grids/sample, one warm-up per case\n", COLS, ROWS, GRIDS);
    if (measure("unchanged", 0)) return 1;
    current[ROWS / 2][COLS / 2] = 1;
    if (measure("one edit", 1)) return 1;
    for (int r = 0; r < ROWS; ++r)
        for (int c = 0; c < COLS; ++c)
            current[r][c] = (uint32_t)(r * COLS + c + 1);
    if (measure("full replacement", COLS * ROWS)) return 1;
    for (int r = 0; r < ROWS; ++r) {
        current[r][0] = 0;
        current[r][COLS - 1] = 0;
    }
    return measure("unchanged edges", (COLS - 2) * ROWS);
}
