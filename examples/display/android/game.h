#ifndef FCM_SHOWCASE_GAME_H
#define FCM_SHOWCASE_GAME_H

#include "batch.h"

/* Generic 320 × 200 software framebuffer and two columns of four keys. */
enum { GAME_W = 320, GAME_H = 200, GAME_KEYS = 8 };
enum { UP = 1, LEFT = 2, RIGHT = 4, DOWN = 8, MENU = 16, OK = 32, USE = 64, FIRE = 128 };

unsigned game_controls(FcmTouch touch);
bool game_frame(Batch *batch, const uint32_t *rgb, unsigned buttons, bool test);

#endif
