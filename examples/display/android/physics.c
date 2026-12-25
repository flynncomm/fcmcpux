/* Optional Box2D example. One metre is 40 logical pixels; positive Y is down. */
#include "physics.h"
#include <box2d/box2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { LIMIT = 48, SCALE = 40, TOP = 64, FLOOR = 466 };
typedef struct {
    b2BodyId body;
    b2ShapeId shape;
    int rx, ry;
    uint16_t ink;
    bool round;
} Piece;

struct Playground {
    b2WorldId world;
    b2BodyId walls;
    b2JointId grab;
    Piece rails[3], pieces[LIMIT];
    int count, next, gravity, ticks, launcher;
    double remainder;
    bool pressed;
};

static b2Vec2 point(int x, int y)
{
    return (b2Vec2){(float)x / SCALE, (float)y / SCALE};
}

static Piece piece(Playground *g, b2BodyType type, int x, int y, float angle,
                   int rx, int ry, bool round, uint16_t ink)
{
    b2BodyDef def = b2DefaultBodyDef();
    def.type = type;
    def.position = point(x, y);
    def.rotation = b2MakeRot(angle);
    Piece p = {.body = b2CreateBody(g->world, &def), .rx = rx, .ry = ry, .ink = ink, .round = round};
    b2ShapeDef shape = b2DefaultShapeDef();
    shape.material.restitution = round ? 0.68f : 0.32f;
    shape.material.friction = 0.39f;
    if (round) {
        b2Circle circle = {.radius = (float)rx / SCALE};
        p.shape = b2CreateCircleShape(p.body, &shape, &circle);
    } else {
        b2Polygon box = b2MakeBox((float)rx / SCALE, (float)ry / SCALE);
        p.shape = b2CreatePolygonShape(p.body, &shape, &box);
    }
    return p;
}

static Piece *drop(Playground *g, int x, int y)
{
    static const uint16_t colors[] = {0x5f39, 0xfda9, 0xabff, 0xff0d, 0x4e9f, 0xfb8e};
    int n = g->next++;
    if (g->next == LIMIT) g->next = 2; /* Keep both pendulums. */
    if (n < g->count) b2DestroyBody(g->pieces[n].body);
    else ++g->count;
    bool round = n < 2 || (n % 4 == 1 || n % 4 == 2);
    int r = n < 2 ? 25 : 15 + (n * 7 % 10);
    g->pieces[n] = piece(g, b2_dynamicBody, x, y, (float)n * 0.31f,
                         r, r, round, colors[n % 6]);
    return &g->pieces[n];
}

Playground *playground_create(void)
{
    Playground *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    b2WorldDef def = b2DefaultWorldDef();
    g->gravity = 1;
    def.gravity = (b2Vec2){0, 17};
    g->world = b2CreateWorld(&def);
    b2BodyDef fixed = b2DefaultBodyDef();
    g->walls = b2CreateBody(g->world, &fixed);
    b2ShapeDef wall = b2DefaultShapeDef();
    const int bounds[][4] = {{400, TOP - 10, 400, 10}, {400, FLOOR + 10, 400, 10},
                             {0, 240, 10, 240}, {800, 240, 10, 240}};
    for (int i = 0; i < 4; ++i) {
        const int *r = bounds[i];
        b2Polygon box = b2MakeOffsetBox((float)r[2] / SCALE, (float)r[3] / SCALE,
                                        point(r[0], r[1]), b2Rot_identity);
        b2CreatePolygonShape(g->walls, &wall, &box);
    }
    for (int i = 0; i < 2; ++i) {
        int anchor = i ? 668 : 132, dx = i ? 73 : -73;
        g->rails[i] = piece(g, b2_staticBody, anchor, 276, i ? -0.21f : 0.21f,
                            106, 7, false, 0x4e9f);
        Piece *bob = drop(g, anchor + dx, 179);
        b2RevoluteJointDef hinge = b2DefaultRevoluteJointDef();
        hinge.bodyIdA = g->walls;
        hinge.bodyIdB = bob->body;
        hinge.localAnchorA = point(anchor, 82);
        hinge.localAnchorB = b2Body_GetLocalPoint(bob->body, hinge.localAnchorA);
        b2CreateRevoluteJoint(g->world, &hinge);
    }
    g->rails[2] = piece(g, b2_kinematicBody, 400, 276, 0.35f, 104, 9, false, 0x5f39);
    b2Body_SetAngularVelocity(g->rails[2].body, 1.8f);
    for (int i = 0; i < 16; ++i)
        drop(g, 207 + (i % 8) * 55, 98 + (i / 8) * 59);
    for (int i = 0; i < 8; ++i)
        drop(g, 51 + i * 99, 386 + i % 3 * 16);
    return g;
}

void playground_destroy(Playground *g)
{
    if (g) b2DestroyWorld(g->world);
    free(g);
}

void playground_flip(Playground *g)
{
    g->gravity = -g->gravity;
    b2World_SetGravity(g->world, (b2Vec2){0, 17.0f * (float)g->gravity});
    for (int i = 0; i < g->count; ++i) b2Body_SetAwake(g->pieces[i].body, true);
}

void playground_touch(Playground *g, FcmTouch t)
{
    if (!t.pressed) {
        if (B2_IS_NON_NULL(g->grab)) b2DestroyJoint(g->grab);
        g->grab = b2_nullJointId;
        g->pressed = false;
        return;
    }
    int x = t.x < 35 ? 35 : t.x > 765 ? 765 : t.x;
    int y = t.y < TOP + 25 ? TOP + 25 : t.y > FLOOR - 25 ? FLOOR - 25 : t.y;
    b2Vec2 target = point(x, y);
    if (g->pressed) {
        if (B2_IS_NON_NULL(g->grab)) b2MouseJoint_SetTarget(g->grab, target);
        return;
    }
    g->pressed = true;
    if (t.y < TOP || t.y >= FLOOR) return;
    Piece *picked = NULL;
    for (int i = g->count - 1; i >= 0; --i)
        if (b2Shape_TestPoint(g->pieces[i].shape, point(t.x, t.y))) {
            picked = &g->pieces[i];
            break;
        }
    if (!picked) picked = drop(g, x, y);
    b2MouseJointDef grab = b2DefaultMouseJointDef();
    grab.bodyIdA = g->walls;
    grab.bodyIdB = picked->body;
    grab.collideConnected = true;
    grab.target = target;
    grab.hertz = 7;
    grab.dampingRatio = 0.85f;
    grab.maxForce = 650.0f * b2Body_GetMass(picked->body);
    g->grab = b2CreateMouseJoint(g->world, &grab);
    b2Body_SetAwake(picked->body, true);
}

static void dot(uint16_t *pixels, int x, int y, int r, uint16_t ink)
{
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx)
            if (dx * dx + dy * dy <= r * r && (unsigned)(x + dx) < WIDTH &&
                (unsigned)(y + dy) < HEIGHT) pixels[(y + dy) * WIDTH + x + dx] = ink;
}

/* Keep the machine moving once the initial cascade settles. Each pad
 * launches the closest loose body back toward the rotor. */
static void pulse(Playground *g)
{
    if (g->pressed) return;
    int side = g->launcher++ % 2;
    b2Vec2 pad = point(side ? 620 : 180, g->gravity > 0 ? FLOOR : TOP);
    Piece *best = NULL;
    float distance = 4.0f;
    for (int i = 2; i < g->count; ++i) {
        b2Vec2 p = b2Body_GetPosition(g->pieces[i].body);
        float d = b2Distance(pad, p);
        if (d < distance && fabsf(p.y - pad.y) < 2.0f) {
            best = &g->pieces[i];
            distance = d;
        }
    }
    if (best) {
        float vx = side ? -4.5f : 4.5f;
        b2Body_SetLinearVelocity(best->body, (b2Vec2){vx, -15.0f * (float)g->gravity});
        b2Body_SetAngularVelocity(best->body, vx);
    }
}

static void draw(uint16_t *pixels, const Piece *p, bool rail)
{
    b2Transform pose = b2Body_GetTransform(p->body);
    int x = (int)roundf(pose.p.x * SCALE), y = (int)roundf(pose.p.y * SCALE);
    int c = (int)roundf(pose.q.c * 256), s = (int)roundf(pose.q.s * 256);
    uint16_t dark = (p->ink & 0xf7de) >> 1;
    if (p->round) {
        int r = p->rx;
        dot(pixels, x, y, r, dark);
        dot(pixels, x, y - 2, r - 2, p->ink);
        dot(pixels, x - r / 3, y - r / 2, r / 6, 0xffff);
        dot(pixels, x + c * r / 512, y + s * r / 512, 2, dark);
        return;
    }
    int w = (abs(c) * p->rx + abs(s) * p->ry) / 256 + 1;
    int h = (abs(s) * p->rx + abs(c) * p->ry) / 256 + 1;
    for (int j = -h; j <= h; ++j) {
        if ((unsigned)(y + j) >= HEIGHT) continue;
        for (int i = -w; i <= w; ++i) {
            if ((unsigned)(x + i) >= WIDTH) continue;
            int u = (c * i + s * j) / 256, v = (c * j - s * i) / 256;
            int a = p->rx - abs(u), b = p->ry - abs(v);
            if (a <= 0 || b <= 0 || a + b < 5) continue;
            uint16_t ink = p->ink;
            if (rail) {
                if (a > 3 && b > 2) ink = abs(u + v) % 18 < 5 ? dark : 0x11a8;
            } else if (a < 3 || b < 3) ink = v < 0 && b < 3 ? 0xffff : dark;
            else if (abs(u) < 4 && abs(v) < 4) ink = dark;
            pixels[(y + j) * WIDTH + x + i] = ink;
        }
    }
    if (rail) {
        dot(pixels, x, y, 11, 0x1126);
        dot(pixels, x, y, 7, p->ink);
        dot(pixels, x, y, 3, 0x1126);
    }
}

void playground_step(Playground *g, Panel *panel, double seconds)
{
    /* Rebase after suspension instead of replaying missed frames. */
    if (seconds > 0) g->remainder += fmin(seconds, 0.1);
    while (g->remainder >= 1.0 / 60) {
        if (++g->ticks == 48) {
            pulse(g);
            g->ticks = 0;
        }
        b2World_Step(g->world, 1.0f / 60, 4);
        g->remainder -= 1.0 / 60;
    }
    uint16_t *pixels = panel->pixels[1 - panel->front];
    FcmDisplay screen = {.frame = {pixels, WIDTH * HEIGHT, WIDTH, WIDTH, HEIGHT, false}};
    FcmDraw d = fcm_display_local(&screen);
    fcm_draw_fill(d, 0, 0, WIDTH, HEIGHT, 0x08c4);
    for (int y = 83; y < FLOOR; y += 24)
        for (int x = 16; x < WIDTH; x += 24) dot(pixels, x, y, 1, 0x21c9);
    fcm_draw_fill(d, 10, TOP, 780, 2, 0x226c);
    fcm_draw_fill(d, 10, FLOOR, 780, 3, 0x226c);
    for (int i = 0; i < 2; ++i) {
        uint16_t x = i ? 552 : 112, y = g->gravity > 0 ? FLOOR + 2 : TOP - 6;
        fcm_draw_fill(d, x, y, 136, 6, 0x124b);
        if (g->launcher % 2 == i)
            fcm_draw_fill(d, x, y, (uint16_t)(1 + 135 * g->ticks / 47), 6, 0x5f39);
    }
    fcm_draw_text(d, 98, 24, 3, 0xffff, "GRAVITY LAB");
    fcm_draw_text(d, 356, 28, 2, 0x5f39, g->gravity == 1 ? "GRAVITY: DOWN" : "GRAVITY: UP");
    char label[24];
    snprintf(label, sizeof label, "%02d / %d BODIES", g->count, LIMIT);
    fcm_draw_text(d, 596, 28, 2, 0x977c, label);
    for (int i = 0; i < 2; ++i) {
        int x = i ? 668 : 132;
        b2Vec2 p = b2Body_GetPosition(g->pieces[i].body);
        int dx = (int)(p.x * SCALE) - x, dy = (int)(p.y * SCALE) - 82;
        for (int j = 0; j <= 128; ++j) dot(pixels, x + dx * j / 128, 82 + dy * j / 128, 1, 0x7495);
        dot(pixels, x, 82, 6, 0x977c);
    }
    for (int i = 0; i < 3; ++i) draw(pixels, &g->rails[i], true);
    for (int i = 0; i < g->count; ++i) draw(pixels, &g->pieces[i], false);
    fcm_draw_present(d);
    panel->front = 1 - panel->front;
}
