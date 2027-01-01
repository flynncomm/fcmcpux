#ifndef FCM_STUDIO_TILES_H
#define FCM_STUDIO_TILES_H

#include "view.h"
#include <string.h>

/* Private Studio v1 format. A raster-order bitmap followed by one 20x20
 * little-endian RGB565 block per set bit, in that same order. No offsets
 * come from the peer. The first message always carries every tile. */
enum {
    TILE = 20, TILES_X = VIEW_W / TILE, TILES_Y = VIEW_H / TILE,
    TILES = TILES_X * TILES_Y, MAP_BYTES = (TILES + 7) / 8,
    TILE_BYTES = TILE * TILE * 2, MAX_FRAME = MAP_BYTES + TILES * TILE_BYTES
};
_Static_assert(VIEW_W % TILE == 0 && VIEW_H % TILE == 0, "whole tiles");
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Studio v1 requires a little-endian host.
#endif

static inline size_t tile_offset(int i)
{
    return (size_t)((i / TILES_X) * TILE * VIEW_W + (i % TILES_X) * TILE);
}

static inline size_t encode_tiles(uint8_t out[MAX_FRAME], const uint16_t *current,
                                  const uint16_t *previous)
{
    memset(out, 0, MAP_BYTES);
    size_t size = MAP_BYTES;
    for (int i = 0; i < TILES; ++i) {
        size_t start = tile_offset(i);
        if (previous) {
            int y = 0;
            for (; y < TILE; ++y) {
                size_t p = start + (size_t)y * VIEW_W;
                if (memcmp(current+p, previous+p, TILE*2)) break;
            }
            if (y == TILE) continue;
        }
        out[i/8] |= (uint8_t)(1u << (i%8));
        for (int y = 0; y < TILE; ++y) {
            memcpy(out+size, current+start+y*VIEW_W, TILE*2);
            size += TILE*2;
        }
    }
    return size;
}

/* The destination holds RASTER_PIXELS words. Only USB preview expands
 * incoming Studio pixels; standalone frames are drawn at surface resolution. */
static inline bool apply_tiles(uint16_t *pixels, const uint8_t *in, size_t size, bool first)
{
    if (!pixels || !in || size < MAP_BYTES || size > MAX_FRAME || (first && size != MAX_FRAME))
        return false;
    if (TILES % 8 && (in[MAP_BYTES-1] >> (TILES%8))) return false;
    size_t expected = MAP_BYTES;
    for (int i = 0; i < TILES; ++i)
        if (in[i/8] & (1u << (i%8))) expected += TILE_BYTES;
    if (size != expected) return false;
    const uint8_t *block = in + MAP_BYTES;
    for (int i = 0; i < TILES; ++i) {
        if (!(in[i/8] & (1u << (i%8)))) continue;
        int x0 = i % TILES_X * TILE * RASTER_SCALE, y0 = i / TILES_X * TILE * RASTER_SCALE;
        for (int y = 0; y < TILE; ++y) {
            uint16_t *dest = pixels + (y0 + y*RASTER_SCALE)*RASTER_W + x0;
            if (RASTER_SCALE == 1) memcpy(dest, block, TILE*2);
            else {
                /* The 203-byte header leaves the first word unaligned. */
                for (int x = 0; x < TILE; ++x) {
                    uint16_t color;
                    memcpy(&color, block+2*x, sizeof color);
                    dest[2*x] = dest[2*x+1] = color;
                }
                memcpy(dest+RASTER_W, dest, 2*TILE*sizeof *dest);
            }
            block += TILE*2;
        }
    }
    return true;
}

#endif
