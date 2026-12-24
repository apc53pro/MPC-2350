// test_package CASE PATH [counts...]
#include "check.h"
#include "../../src/core/arena.h"
#include "../../src/core/hl_map.h"
#include <string.h>

int main(int argc, char **argv) {
    CHECK(argc >= 3);
    HlMap map;
    if (!strcmp(argv[1], "small-arena")) arena_limit(1024);
    uint32_t mark = arena_mark();
    int status = map_load(argv[2], &map);
    if (strcmp(argv[1], "good")) {
        CHECK_EQ(arena_mark(), mark);
        CHECK(!map.planes);
        return 10 + status;
    }
    CHECK_EQ(status, PKG_OK);
    for (int i = 3; i < argc; ++i) CHECK_EQ(map.count[i - 2], atoi(argv[i]));
    char text[32];
    CHECK(map_entity_value(&map, "worldspawn", "classname", text, sizeof text));
    CHECK(!map_entity_value(&map, "no_such_thing", "classname", text, sizeof text));
    return 0;
}
