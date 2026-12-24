// test_move CASE MAP
#include "check.h"
#include "static_player.h"
#include "../../src/core/brushes.h"
#include "../../src/core/trace.h"
#include <math.h>
#include <string.h>

static Player settle(void) {
    Player p;
    MoveInput none = {0};
    CHECK(move_spawn(&p));
    for (int i = 0; i < 100; ++i) move_player(&p, &none, 0.02f);
    return p;
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    HlMap map;
    CHECK_EQ(map_load(argv[2], &map), PKG_OK);
    brushes_load(&map);
    static_init(&map);
    MoveInput ahead = {.forward = 400};
    if (!strcmp(argv[1], "stand")) {
        Player p = settle(), before = p;
        CHECK(p.on_ground);
        CHECK_EQ(trace_stuck(p.origin, HULL_STAND), -2);
        float far = 0;
        for (int turn = 0; turn < 8; ++turn) {
            p = before;
            p.angles[1] = turn * 45.0f;
            for (int i = 0; i < 50; ++i) move_player(&p, &ahead, 0.02f);
            float d = hypotf(p.origin[0] - before.origin[0], p.origin[1] - before.origin[1]);
            if (d > far) far = d;
            CHECK_EQ(trace_stuck(p.origin, p.hull), -2);
        }
        CHECK(far > 100 && far < 330);      // one second at 320 units a second, less the start
    } else if (!strcmp(argv[1], "jump")) {
        Player p = settle();
        float floor = p.origin[2], top = floor;
        MoveInput jump = {.buttons = MOVE_JUMP};
        for (int i = 0; i < 40; ++i) { move_player(&p, &jump, 0.02f); if (p.origin[2] > top) top = p.origin[2]; }
        CHECK(top > floor + 20 && top < floor + 50);        // 45 units in open space
    } else if (!strcmp(argv[1], "crouch")) {
        Player p = settle();
        MoveInput crouch = {.buttons = MOVE_CROUCH};
        for (int i = 0; i < 60; ++i) move_player(&p, &crouch, 0.02f);
        CHECK_EQ(p.hull, HULL_CROUCH);
        CHECK(p.eye < 20);
    } else if (!strcmp(argv[1], "long-frame")) {
        Player start = settle();
        for (int turn = 0; turn < 8; ++turn) {
            Player a = start, b = start;
            a.angles[1] = b.angles[1] = turn * 45.0f;
            move_player(&a, &ahead, 1.0f);
            for (int i = 0; i < 20; ++i) move_player(&b, &ahead, 0.05f);
            CHECK(fabsf(a.origin[0] - b.origin[0]) < 0.5f && fabsf(a.origin[1] - b.origin[1]) < 0.5f);
        }
    } else if (!strcmp(argv[1], "in-wall")) {
        Player p = settle();
        const HlSubmodel *w = &map.submodels[0];
        int tried = 0;
        for (int i = 0; i < 400 && tried < 10; ++i) {
            float q[3];
            for (int k = 0; k < 3; ++k) q[k] = w->mins[k] + (w->maxs[k] - w->mins[k]) * ((i * (37 + 11 * k)) % 97) / 97.0f;
            if (trace_stuck(q, HULL_STAND) != -1) continue;
            ++tried;
            memcpy(p.origin, q, sizeof q);
            memset(p.velocity, 0, sizeof p.velocity);
            for (int j = 0; j < 100; ++j) { p.angles[1] += 7; move_player(&p, &ahead, 0.05f); }
            for (int k = 0; k < 3; ++k) CHECK(isfinite(p.origin[k]));
        }
        CHECK(tried == 10);
    } else if (!strcmp(argv[1], "fly")) {
        Player p = settle();
        p.fly = 1;
        p.angles[0] = 90;       // straight down, through the floor
        float z = p.origin[2];
        for (int i = 0; i < 50; ++i) move_player(&p, &ahead, 0.02f);
        CHECK(p.origin[2] < z - 100);
    } else if (!strcmp(argv[1], "trace")) {
        // Its own list of things around the player gives the same answers as trace_move.
        const HlSubmodel *w = &map.submodels[0];
        uint32_t seed = 1;
        int hits = 0;
        for (int i = 0; i < 20000; ++i) {
            float a[3], b[3], fraction, normal[3];
            for (int k = 0; k < 3; ++k) {
                seed = seed * 1664525u + 1013904223u;
                a[k] = w->mins[k] + (w->maxs[k] - w->mins[k]) * (float)(seed >> 8) / 16777216.0f;
                seed = seed * 1664525u + 1013904223u;
                b[k] = a[k] + ((float)(seed >> 8) / 16777216.0f - 0.5f) * 600;
            }
            Trace t;
            trace_move(a, b, i % 3, -2, &t);
            int brush = static_trace(a, b, i % 3, &fraction, normal);
            CHECK(fraction == t.fraction);
            CHECK_EQ(brush, t.brush);
            if (!t.start_solid) CHECK(!memcmp(normal, t.normal, sizeof normal));
            hits += t.brush >= 0;
        }
        CHECK(hits > 0);
    } else return 2;
    return 0;
}
