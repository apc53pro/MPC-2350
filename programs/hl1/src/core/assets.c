#include "assets.h"
#include "arena.h"
#include "../platform/plat.h"
#include <stddef.h>
#include <string.h>
#include <strings.h>

const uint8_t *asset_pack __attribute__((section(".data"))) = NULL;     // build_narm.py has the loader fill it in

static const uint8_t *map_pack;

void assets_forget_map(void) { map_pack = NULL; }

int assets_of_map(const char *path) {
    uint32_t bytes;
    map_pack = NULL;
    if (plat_file_size(path, &bytes) || bytes < 8) return 1;        // none: such models are drawn as boxes
    uint8_t *to = arena_alloc(bytes);
    if (!to) return 0;
    if (!plat_file_read(path, to, 0, bytes) && !memcmp(to, "HLPK", 4)) map_pack = to;
    return 1;
}

static const void *find_in(const uint8_t *pack, const char *name, uint32_t *bytes) {
    typedef struct { uint32_t name, at, bytes; } Entry;
    if (!pack) return NULL;
    const Entry *entries = (const Entry *)(pack + 8);
    int low = 0, high = (int)((const uint32_t *)pack)[1] - 1;
    while (low <= high) {
        int middle = (low + high) / 2, order = strcasecmp(name, (const char *)pack + entries[middle].name);
        if (!order) {
            if (bytes) *bytes = entries[middle].bytes;
            return pack + entries[middle].at;
        }
        if (order < 0) high = middle - 1; else low = middle + 1;
    }
    return NULL;
}

const void *asset_find(const char *name, uint32_t *bytes) {
    const void *found = find_in(*(const uint8_t *volatile *)&asset_pack, name, bytes);
    return found ? found : find_in(map_pack, name, bytes);
}
