// test_trace MAP COUNT: random traces must equal Xash3D's exactly.
#include "check.h"
#include "../../src/core/brushes.h"
#include "xash_reference.h"
#include <string.h>

static uint32_t seed = 12345;
static float random_between(float a, float b) {
    seed = seed * 1664525u + 1013904223u;
    return a + (b - a) * (float)(seed >> 8) / 16777216.0f;
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    HlMap map;
    CHECK_EQ(map_load(argv[1], &map), PKG_OK);
    brushes_load(&map);
    trace_init(&map);
    ref_init(&map);
    const HlSubmodel *w = &map.submodels[0];
    int hits = 0, brush_hits = 0, solid = 0;
    for (int i = 0; i < atoi(argv[2]); ++i) {
        float a[3], b[3];
        // Half start anywhere; half start near a brush entity, which are small targets.
        const HlBrush *near = i & 1 && brush_count ? &brushes[i / 2 % brush_count] : NULL;
        const HlSubmodel *m = near ? &map.submodels[near->model] : w;
        float reach = i & 2 ? 64 : 600;
        for (int k = 0; k < 3; ++k) {
            float origin = near ? near->origin[k] : 0, pad = near ? 80 : 0;
            a[k] = random_between(m->mins[k] + origin - pad, m->maxs[k] + origin + pad);
            b[k] = i % 5 == 0 && k != i % 3 ? a[k] : a[k] + random_between(-reach, reach);
        }
        for (int size = 0; size < 4; ++size) {
            Trace mine, theirs;
            trace_move(a, b, size, -2, &mine);
            ref_trace(a, b, size, &theirs);
            if (memcmp(&mine, &theirs, sizeof mine)) {
                printf("trace %d size %d: fraction %.9g / %.9g, brush %d / %d, solid %d%d / %d%d, end %g %g %g / %g %g %g\n",
                       i, size, mine.fraction, theirs.fraction, mine.brush, theirs.brush, mine.all_solid,
                       mine.start_solid, theirs.all_solid, theirs.start_solid, mine.end[0], mine.end[1], mine.end[2],
                       theirs.end[0], theirs.end[1], theirs.end[2]);
                return 1;
            }
            CHECK_EQ(trace_stuck(a, size), ref_stuck(a, size));
            hits += mine.fraction < 1 && !mine.start_solid;
            brush_hits += mine.brush >= 0;
            solid += mine.start_solid;
        }
    }
    printf("hits %d brush %d solid %d\n", hits, brush_hits, solid);
    CHECK(hits > 100 && brush_hits > 100 && solid > 100);
    return 0;
}
