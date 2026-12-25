#ifndef FCM_SHOWCASE_PHYSICS_H
#define FCM_SHOWCASE_PHYSICS_H

#include "panel.h"

typedef struct Playground Playground;

Playground *playground_create(void);
void playground_destroy(Playground *game);
void playground_flip(Playground *game);
void playground_touch(Playground *game, FcmTouch touch);
void playground_step(Playground *game, Panel *panel, double seconds);

#endif
