#include "physics.h"
#include "../../../tests/require_assert.h"
#include <stdio.h>
#include <string.h>

int main(void)
{
    static Panel p;
    for (int j = 0; j < 3; ++j) {
        Playground *g = playground_create();
        assert(g);
        playground_step(g, &p, 0);
        playground_step(g, &p, 1.0 / 60);
        assert(memcmp(p.pixels[0], p.pixels[1], sizeof p.pixels[0]));
        for (unsigned i = 0; i < 360; ++i) {
            if (i % 47 == 0) playground_flip(g);
            playground_touch(g, (FcmTouch){(uint16_t)(i * 37 % WIDTH), (uint16_t)(i * 31 % HEIGHT), i % 3 != 2});
            playground_step(g, &p, i % 71 ? 1.0 / 60 : 120.0);
        }
        playground_destroy(g);
    }
    puts("PASS: Box2D steps, drag/release, recycling, gravity, pause and teardown");
    return 0;
}
