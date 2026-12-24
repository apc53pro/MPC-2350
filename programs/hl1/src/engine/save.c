/*
save.c - maps as the player left them, travel between maps, and saved games
The steps follow Xash3D FWGS, engine/server/sv_save.c
Copyright (C) 2008 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350: written anew, with file formats of its own.
*/
#include "server.h"
#include "../core/arena.h"
#include "../render/decals.h"
#include "../platform/plat.h"

// The game writes its entities itself. Around that, a level file (/hl/now-<map>.sav) is:
//   LevelHead, a Row for each entity, the marks on the walls, the game's data, the names of its fields, each ended by a zero.
// A saved game (/hl/save<slot>.sav) is: GameHead, the game's global data and its field names, then level files.
enum { VERSION = 2, FIELD_NAMES = 4095, LEVELS = 48, STEP = 64 * 1024 };
typedef struct {
    char magic[4];
    uint32_t version;
    char map[32];
    float time, skill;
    int32_t view, entities, exits;
    uint32_t data_bytes, name_bytes;
    int32_t decals;                     // after the rows
    char light[64][LIGHT_PATTERN];
    LEVELLIST exit[MAX_LEVEL_CONNECTIONS];
} LevelHead;
typedef struct { int32_t id, at, bytes, flags; char class[40]; } Row;
typedef struct {
    char magic[4];                      // written last, so that a file that was cut off is not used
    uint32_t version, stamp;            // the highest stamp is the newest game
    char map[32];
    float time;
    uint32_t data_bytes, name_bytes, levels;
    struct { char map[32]; uint32_t bytes; } level[LEVELS];
} GameHead;

static char visited[LEVELS][32];
static int visits;

void save_forget_levels(void) { visits = 0; }

// ---- Names for the methods that entities call later. They must outlive a new build of the program.

extern const struct { unsigned hash; void (*method)(void); } game_methods[];
extern const int game_method_count;

const char *method_name(uint32_t method) {
    static char name[16];
    if (method < 4096) snprintf(name, sizeof name, "v%u", (unsigned)method);     // a virtual one: its place in the class's table
    else {
        int i = 0;
        while (i < game_method_count && (uint32_t)(uintptr_t)game_methods[i].method != method) ++i;
        if (i == game_method_count) { game_print("a method has no name\n"); return ""; }
        snprintf(name, sizeof name, "%08x", game_methods[i].hash);
    }
    return name;
}

uint32_t method_number(const char *name) {
    if (name[0] == 'v') return (uint32_t)atoi(name + 1);
    uint32_t hash = 0;
    for (; *name; ++name) hash = hash << 4 | (uint32_t)(*name <= '9' ? *name - '0' : *name - 'a' + 10);
    for (int low = 0, high = game_method_count - 1; low <= high;) {
        int middle = (low + high) / 2;
        if (game_methods[middle].hash == hash) return (uint32_t)(uintptr_t)game_methods[middle].method;
        if (game_methods[middle].hash > hash) high = middle - 1; else low = middle + 1;
    }
    return 0;
}

// ---- The structure shared with the game, in the free part of the arena.

static char *level_path(const char *map) {
    static char path[64];
    snprintf(path, sizeof path, "/hl/now-%s.sav", map);
    return path;
}

// Room for the tables; the rest of the arena becomes the data. head_bytes: to keep free before it. NULL if there is no room.
static uint8_t *begin(SAVERESTOREDATA *d, int entities, uint32_t head_bytes) {
    memset(d, 0, sizeof *d);
    d->pTokens = arena_alloc(FIELD_NAMES * sizeof *d->pTokens);
    d->pTable = arena_alloc((uint32_t)(entities + 1) * sizeof *d->pTable);
    uint32_t room = arena_room() & ~7u;
    head_bytes = (head_bytes + 7) & ~7u;
    if (!d->pTokens || !d->pTable || room < head_bytes + STEP) return NULL;
    uint8_t *block = arena_alloc(room);
    if (!block) return NULL;
    memset(d->pTokens, 0, FIELD_NAMES * sizeof *d->pTokens);
    memset(d->pTable, 0, (uint32_t)(entities + 1) * sizeof *d->pTable);
    d->tokenCount = FIELD_NAMES;
    d->tableCount = entities;
    d->pBaseData = d->pCurrentData = (char *)block + head_bytes;
    d->bufferSize = (int)(room - head_bytes);
    strncpy(d->szCurrentMapName, string_text(server.globals->mapname), sizeof d->szCurrentMapName - 1);
    server.globals->pSaveData = d;
    return block;
}

// Puts the field names after the data. Returns their size, 0 if they do not fit.
static uint32_t put_names(SAVERESTOREDATA *d) {
    char *to = d->pBaseData + d->size, *end = d->pBaseData + d->bufferSize, *start = to;
    for (int i = 0; i < d->tokenCount; ++i) {
        const char *name = d->pTokens[i] ? d->pTokens[i] : "";
        size_t n = strlen(name) + 1;
        if (n > (size_t)(end - to)) return 0;
        memcpy(to, name, n);
        to += n;
    }
    return (uint32_t)(to - start);
}

static int get_names(SAVERESTOREDATA *d, char *text, uint32_t bytes) {
    if (!(d->pTokens = arena_alloc(FIELD_NAMES * sizeof *d->pTokens)) || !bytes || text[bytes - 1]) return 0;
    char *end = text + bytes;
    d->tokenCount = FIELD_NAMES;
    for (int i = 0; i < FIELD_NAMES; ++i) {
        if (text >= end) return 0;
        d->pTokens[i] = *text ? text : NULL;
        text += strlen(text) + 1;
    }
    return 1;
}

static void seek(SAVERESTOREDATA *d, int i) {
    d->currentIndex = i;
    d->size = d->pTable[i].location;
    d->pCurrentData = d->pBaseData + d->size;
}

// ---- One map.

static int write_level(void) {
    static SAVERESTOREDATA d;
    const char *map = string_text(server.globals->mapname);
    int count = server.count, known = 0;
    uint32_t before = sizeof(LevelHead) + (uint32_t)count * sizeof(Row) + MAX_DECALS * sizeof(Decal);
    LevelHead *head = (LevelHead *)begin(&d, count, before);
    if (!head) return 0;
    before = (before + 7) & ~7u;
    memset(head, 0, before);
    Row *row = (Row *)(head + 1);
    server.globals->time = d.time = server.time;
    for (int i = 0; i < count; ++i) { d.pTable[i].id = i; d.pTable[i].pent = edict_num(i); }
    server.dll.pfnParmsChangeLevel();           // the exits, and what goes with the player through each
    for (int i = 0; i < count; ++i) {
        edict_t *e = edict_num(i);
        ENTITYTABLE *t = &d.pTable[i];
        d.currentIndex = i;
        while (d.size & 3) { *d.pCurrentData++ = 0; ++d.size; }
        t->location = d.size;
        if (!e->free && e->pvPrivateData && !(e->v.flags & FL_KILLME)) server.dll.pfnSave(e, &d);
        if (e->v.flags & FL_CLIENT) t->flags |= (int)FENTTABLE_PLAYER;
        row[i] = (Row){t->id, t->location, t->size, t->flags, ""};
        if (t->size) strncpy(row[i].class, string_text(t->classname), sizeof row[i].class - 1);
        if (d.size > d.bufferSize - 1024) return 0;
    }
    memcpy(head->magic, "HLLV", 4);
    head->version = VERSION;
    strncpy(head->map, map, sizeof head->map - 1);
    head->time = server.time;
    head->skill = setting("skill");
    head->view = valid_edict(view_entity) ? edict_index(view_entity) : -1;
    head->entities = count;
    head->exits = d.connectionCount;
    memcpy(head->exit, d.levelList, sizeof head->exit);
    memcpy(head->light, light_pattern, sizeof head->light);
    head->decals = decals_copy((Decal *)(row + count));
    head->data_bytes = (uint32_t)d.size;
    if (!(head->name_bytes = put_names(&d))) return 0;
    if (plat_file_write(level_path(map), head, 0, before + head->data_bytes + head->name_bytes)) return 0;
    for (int i = 0; i < visits; ++i) known |= !strcmp(visited[i], map);
    if (known) return 1;
    if (visits == LEVELS) return 0;
    strncpy(visited[visits++], map, sizeof visited[0] - 1);
    return 1;
}

int save_level(void) {
    uint32_t mark = arena_mark();
    int done = write_level();
    server.globals->pSaveData = NULL;
    arena_release(mark);
    if (!done) game_print("the map could not be saved\n");
    return done;
}

// Reads a level file into the arena. NULL if there is none for this game.
static LevelHead *read_level(const char *map, SAVERESTOREDATA *d) {
    uint32_t bytes, before;
    int known = 0;
    for (int i = 0; i < visits; ++i) known |= !strcasecmp(visited[i], map);
    if (!known || plat_file_size(level_path(map), &bytes) || bytes < sizeof(LevelHead)) return NULL;
    LevelHead *head = arena_alloc(bytes);
    if (!head || plat_file_read(level_path(map), head, 0, bytes)) { game_print("a saved map cannot be read\n"); return NULL; }
    if (memcmp(head->magic, "HLLV", 4) || head->version != VERSION || head->entities < 1 || head->entities > MAX_ENTITIES ||
        head->decals < 0 || head->decals > MAX_DECALS || head->exits < 0 || head->exits > MAX_LEVEL_CONNECTIONS) return NULL;
    before = (uint32_t)(sizeof(LevelHead) + (uint32_t)head->entities * sizeof(Row) + MAX_DECALS * sizeof(Decal) + 7) & ~7u;
    if (before > bytes || head->data_bytes > bytes - before || head->name_bytes != bytes - before - head->data_bytes) return NULL;
    memset(d, 0, sizeof *d);
    d->pBaseData = (char *)head + before;
    d->bufferSize = (int)head->data_bytes;
    d->pTable = arena_alloc((uint32_t)head->entities * sizeof *d->pTable);
    if (!d->pTable || !get_names(d, d->pBaseData + head->data_bytes, head->name_bytes)) return NULL;
    d->tableCount = head->entities;
    d->connectionCount = head->exits;
    memcpy(d->levelList, head->exit, sizeof d->levelList);
    strncpy(d->szCurrentMapName, map, sizeof d->szCurrentMapName - 1);
    d->fUseLandmark = 1;
    const Row *row = (const Row *)(head + 1);
    for (int i = 0; i < head->entities; ++i) {
        if (row[i].at < 0 || row[i].bytes < 0 || (uint32_t)row[i].at + (uint32_t)row[i].bytes > head->data_bytes) return NULL;
        d->pTable[i] = (ENTITYTABLE){row[i].id, NULL, row[i].at, row[i].bytes, row[i].flags, 0};
    }
    server.globals->pSaveData = d;
    return head;
}

static int restore_level(const char *map) {
    static SAVERESTOREDATA d;
    LevelHead *head = read_level(map, &d);
    if (!head) return 0;
    Row *row = (Row *)(head + 1);
    setting_put("skill", head->skill);
    server.time = server.globals->time = d.time = head->time;
    for (int i = 0; i < d.tableCount; ++i) {
        ENTITYTABLE *t = &d.pTable[i];
        if (!t->size || t->flags & (int)FENTTABLE_REMOVED) continue;
        t->classname = string_alloc(row[i].class);
        t->pent = t->id <= PLAYER ? edict_create_at(edict_num(t->id), t->classname) : edict_create(t->classname);
    }
    for (int i = 0; i < d.tableCount; ++i) {
        edict_t *e = d.pTable[i].pent;
        if (!e) continue;
        seek(&d, i);
        if (server.dll.pfnRestore(e, &d, 0) < 0) { e->v.flags |= FL_KILLME; d.pTable[i].pent = NULL; }
        else if (i && !e->free) SV_LinkEdict(e, 0);
    }
    memcpy(light_pattern, head->light, sizeof head->light);
    decals_put((const Decal *)(row + d.tableCount), head->decals);
    if (head->view > 0 && head->view < d.tableCount) view_entity = d.pTable[head->view].pent;
    edict_free_marked();
    return 1;
}

int save_restore(const char *map) {
    uint32_t mark = arena_mark();
    int done = restore_level(map);
    server.globals->pSaveData = NULL;
    arena_release(mark);
    return done;
}

// ---- What comes along from the maps around this one.

static void landmark_at(const SAVERESTOREDATA *d, const char *name, float *out) {
    VectorClear(out);
    for (int i = 0; i < d->connectionCount; ++i)
        if (!strcmp(d->levelList[i].landmarkName, name)) { VectorCopy(d->levelList[i].vecLandmarkOrigin, out); return; }
}

// Brings the entities whose flags match. Returns how many left the other map, whose table then says so.
static int bring(SAVERESTOREDATA *d, Row *row, int mask) {
    int moved = 0;
    for (int i = 0; i < d->tableCount; ++i) {
        ENTITYTABLE *t = &d->pTable[i];
        if (!t->size || !(t->flags & mask) || !t->id) continue;
        t->classname = string_alloc(row[i].class);
        t->pent = t->id == PLAYER ? edict_create_at(edict_num(PLAYER), t->classname) : edict_create(t->classname);
    }
    for (int i = 0; i < d->tableCount; ++i) {
        ENTITYTABLE *t = &d->pTable[i];
        edict_t *e = t->pent;
        if (!valid_edict(e)) continue;
        seek(d, i);
        if (t->flags & (int)FENTTABLE_GLOBAL) {     // its state goes to the same entity here; this one was only the carrier
            if (server.dll.pfnRestore(e, d, 1) > 0) ++moved;
            else e->v.flags |= FL_KILLME;
        } else if (server.dll.pfnRestore(e, d, 0) < 0) e->v.flags |= FL_KILLME;
        else if (!e->free) {
            vec3_t middle;
            SV_LinkEdict(e, 0);
            VectorAverage(e->v.absmin, e->v.absmax, middle);
            int carried = e->v.movetype == MOVETYPE_FOLLOW && e->v.aiment && e->v.aiment->v.flags & FL_CLIENT;
            if (!(t->flags & (int)FENTTABLE_PLAYER) && !carried && SV_PointContents(middle) == CONTENTS_SOLID) e->v.flags |= FL_KILLME;
            else { row[i].flags = t->flags = (int)FENTTABLE_REMOVED; ++moved; }
        }
        edict_free_marked();
    }
    return moved;
}

int save_neighbors(const char *from, const char *landmark) {
    static SAVERESTOREDATA here, d;
    int player = 0;
    memset(&here, 0, sizeof here);
    server.globals->pSaveData = &here;
    server.dll.pfnParmsChangeLevel();
    for (int i = 0; i < here.connectionCount; ++i) {
        const char *map = here.levelList[i].mapName;
        int again = 0, mask = 0, is_from = !strcasecmp(map, from);
        for (int k = 0; k < i; ++k) again |= !strcasecmp(here.levelList[k].mapName, map);
        if (again) continue;
        uint32_t mark = arena_mark();
        LevelHead *head = read_level(map, &d);
        if (head) {
            vec3_t to, was;
            landmark_at(&here, landmark, to);
            landmark_at(&d, landmark, was);
            VectorSubtract(to, was, d.vecLandmarkOffset);
            d.time = server.time;
            for (int k = 0; k < d.connectionCount; ++k)
                if (!strcasecmp(d.levelList[k].mapName, string_text(server.globals->mapname))) mask |= 1 << k;
            if (is_from) mask |= (int)FENTTABLE_PLAYER;
            if (mask && bring(&d, (Row *)(head + 1), mask) &&
                plat_file_change(level_path(map), head, 0, (uint32_t)(sizeof *head + (uint32_t)head->entities * sizeof(Row))))
                game_print("a map's list of entities could not be written\n");
            if (is_from) player = edict_num(PLAYER)->pvPrivateData != NULL;
        }
        arena_release(mark);
    }
    server.globals->pSaveData = NULL;
    if (setting("sv_newunit") != 0) {           // no way back from here
        save_forget_levels();
        setting_put("sv_newunit", 0);
    }
    return player;
}

// ---- Saved games.

static char *slot_path(int slot) {
    static char path[] = "/hl/save0.sav";
    path[8] = (char)('0' + slot);
    return path;
}

static int look(int slot, GameHead *head) {
    uint32_t bytes;
    return !plat_file_size(slot_path(slot), &bytes) && bytes >= sizeof *head && !plat_file_read(slot_path(slot), head, 0, sizeof *head) &&
           !memcmp(head->magic, "HLSV", 4) && head->version == VERSION && head->levels <= LEVELS;
}

void save_look(int slot, SaveInfo *info) {
    static GameHead head;
    memset(info, 0, sizeof *info);
    if (!look(slot, &head)) return;
    info->used = 1;
    info->time = head.time;
    strncpy(info->map, head.map, sizeof info->map - 1);
}

static int newest(uint32_t *stamp) {
    static GameHead head;
    int best = -1;
    *stamp = 0;
    for (int i = 0; i < SAVE_SLOTS; ++i) if (look(i, &head) && head.stamp > *stamp) { *stamp = head.stamp; best = i; }
    return best;
}
int save_newest(void) { uint32_t stamp; return newest(&stamp); }

// Copies between files through the free part of the arena.
static int copy(const char *from, uint32_t from_at, const char *to, uint32_t to_at, uint32_t bytes) {
    uint32_t mark = arena_mark();
    uint8_t *part = arena_alloc(STEP);
    int good = part != NULL;
    for (uint32_t at = 0, n; good && at < bytes; at += n) {
        n = bytes - at < STEP ? bytes - at : STEP;
        good = !plat_file_read(from, part, from_at + at, n) && !plat_file_write(to, part, to_at + at, n);
    }
    arena_release(mark);
    return good;
}

int save_game(int slot) {
    static GameHead head;
    static SAVERESTOREDATA d;
    if (edict_num(PLAYER)->v.health <= 0 || !save_level()) return 0;
    memset(&head, 0, sizeof head);
    newest(&head.stamp);
    ++head.stamp;
    head.version = VERSION;
    head.time = server.time;
    strncpy(head.map, string_text(server.globals->mapname), sizeof head.map - 1);
    uint32_t mark = arena_mark(), at = sizeof head;
    int good = begin(&d, 0, 0) != NULL;
    if (good) {
        d.time = server.time;
        server.dll.pfnSaveGlobalState(&d);
        head.data_bytes = (uint32_t)d.size;
        head.name_bytes = put_names(&d);
        good = head.name_bytes && !plat_file_write(slot_path(slot), &head, 0, sizeof head) &&
               !plat_file_write(slot_path(slot), d.pBaseData, at, head.data_bytes + head.name_bytes);
    }
    server.globals->pSaveData = NULL;
    arena_release(mark);
    at += head.data_bytes + head.name_bytes;
    for (int i = 0; good && i < visits; ++i) {
        uint32_t bytes;
        if (plat_file_size(level_path(visited[i]), &bytes)) { good = 0; break; }
        good = copy(level_path(visited[i]), 0, slot_path(slot), at, bytes);
        strcpy(head.level[head.levels].map, visited[i]);
        head.level[head.levels++].bytes = bytes;
        at += bytes;
    }
    memcpy(head.magic, "HLSV", 4);
    if (!good || plat_file_change(slot_path(slot), &head, 0, sizeof head)) { game_print("the game could not be saved\n"); return 0; }
    return 1;
}

int save_open(int slot, SaveInfo *info) {
    static GameHead head;
    static SAVERESTOREDATA d;
    if (!look(slot, &head)) return 0;
    uint32_t mark = arena_mark(), at = sizeof head, bytes = head.data_bytes + head.name_bytes;
    char *data = arena_alloc(bytes);
    memset(&d, 0, sizeof d);
    int good = data && !plat_file_read(slot_path(slot), data, at, bytes) && get_names(&d, data + head.data_bytes, head.name_bytes);
    if (good) {
        d.pBaseData = d.pCurrentData = data;
        d.bufferSize = (int)head.data_bytes;
        server.globals->pSaveData = &d;
        server.dll.pfnResetGlobalState();
        server.dll.pfnRestoreGlobalState(&d);
        server.globals->pSaveData = NULL;
    }
    arena_release(mark);
    visits = 0;
    at += bytes;
    for (uint32_t i = 0; good && i < head.levels; ++i) {
        good = copy(slot_path(slot), at, level_path(head.level[i].map), 0, head.level[i].bytes);
        strcpy(visited[visits++], head.level[i].map);
        at += head.level[i].bytes;
    }
    info->used = good;
    info->time = head.time;
    strncpy(info->map, head.map, sizeof info->map);
    return good;
}
