// Entity records, their strings and private data, and spawning from the
// map's entity text. The rules for reuse and for the order in which keys are
// handed over are the engine's, because the game code depends on them.
#include "server.h"
#include "../core/arena.h"
#include "../core/pool.h"
#include "../core/text_scan.h"
#include "../platform/plat.h"

extern const struct { const char *name; void (*make)(entvars_t *); } game_classes[];
extern const int game_class_count;
void run_constructors(void);

enum { OVERFLOW = MAX_ENTITIES - 1, STRING_BUCKETS = 1024 };

Server server;
GameStats game_stats;
static globalvars_t globals;
static int loaded;

int valid_edict(const edict_t *e) { return e && !e->free; }
int edict_index(const edict_t *e) { return e ? (int)(e - server.edicts) : 0; }

// ---- Strings. The game holds them as distances from an empty string.

static const char no_text[4] = "";
static char *string_pool;
static struct Text { struct Text *next; char text[]; } *bucket[STRING_BUCKETS];

const char *string_text(string_t s) { return no_text + (int)s; }
string_t string_of(const char *text) { return (string_t)((uintptr_t)text - (uintptr_t)no_text); }

static uint32_t hash_of(const char *text, uint32_t *length) {
    uint32_t hash = 2166136261u;
    const char *s = text;
    for (; *s; ++s) hash = (hash ^ (uint8_t)*s) * 16777619u;
    *length = (uint32_t)(s - text);
    return (hash ^ hash >> 15) % STRING_BUCKETS;
}

string_t string_alloc(const char *text) {
    if (!text || !*text) return 0;
    uint32_t length, hash = hash_of(text, &length);
    uint32_t need = ((uint32_t)sizeof(struct Text) + length + 4) & ~3u;
    if (need + (uint32_t)game_stats.string_bytes > STRING_BYTES) return 0;
    struct Text *t = (struct Text *)(string_pool + game_stats.string_bytes);
    char *to = t->text;
    for (const char *s = text; *s; ++s) {
        if (s[0] == '\\' && s[1] == 'n') { *to++ = '\n'; ++s; } else *to++ = *s;
    }
    *to = 0;
    for (struct Text *u = bucket[hash]; u; u = u->next) if (!strcmp(u->text, t->text)) return string_of(u->text);
    t->next = bucket[hash];
    bucket[hash] = t;
    game_stats.string_bytes += (int)need;
    return string_of(t->text);
}

// ---- Records.

// For files. The last part of the heap is kept for objects, whose code does not check for NULL.
void *file_memory(uint32_t bytes) {
    return pool_used() + bytes > HEAP_BYTES - HEAP_RESERVE ? NULL : pool_alloc(bytes);
}

static void free_private(edict_t *e) {
    if (!e->pvPrivateData) return;
    pool_free(e->pvPrivateData);
    e->pvPrivateData = NULL;
}

static void clear(edict_t *e) {
    free_private(e);
    memset(&e->v, 0, sizeof e->v);
    e->v.pContainingEntity = e;
    memset(e->v.controller, 0x7f, sizeof e->v.controller);
    e->free = 0;
}

edict_t *edict_alloc(void) {
    if (pool_used() > HEAP_BYTES - HEAP_RESERVE) return NULL;
    for (int i = PLAYER + 1; i < server.count; ++i) {
        edict_t *e = edict_num(i);
        // A freed record rests for a while, so that nothing takes the new entity for the old one.
        if (e->free && (e->freetime < 2 || server.time - e->freetime > 0.5f)) { clear(e); return e; }
    }
    if (server.count >= OVERFLOW) return NULL;
    edict_t *e = edict_num(server.count++);
    clear(e);
    return e;
}

// A record that is never drawn, moved or asked to think.
edict_t *edict_spare(void) {
    edict_t *e = edict_num(OVERFLOW);
    ++e->serialnumber;
    clear(e);
    game_print("out of entities\n");
    return e;
}

void edict_free(edict_t *e) {
    if (e->free) return;
    SV_UnlinkEdict(e);
    free_private(e);
    e->freetime = server.time;
    ++e->serialnumber;                          // handles to it now read as empty
    e->v.solid = SOLID_NOT;
    e->v.flags = e->v.model = e->v.modelindex = e->v.colormap = e->v.skin = 0;
    e->v.takedamage = e->v.frame = e->v.scale = e->v.gravity = 0;
    e->v.nextthink = -1;
    VectorClear(e->v.angles);
    VectorClear(e->v.origin);
    e->free = 1;
}

void edict_free_marked(void) {
    for (int i = PLAYER + 1; i < server.count; ++i) if (edict_num(i)->v.flags & FL_KILLME) edict_free(edict_num(i));
}

void *edict_private(edict_t *e, int bytes) {
    if (!e) e = edict_spare();
    free_private(e);
    return e->pvPrivateData = pool_alloc((uint32_t)bytes);
}

static int find_class(const char *name) {
    int low = 0, high = game_class_count - 1;
    while (low <= high) {
        int middle = (low + high) / 2, order = strcmp(name, game_classes[middle].name);
        if (!order) return middle;
        if (order < 0) high = middle - 1; else low = middle + 1;
    }
    return -1;
}

static void note_unknown(const char *name) {
    for (int i = 0; i < 8; ++i) {
        if (!game_stats.unknown[i]) game_stats.unknown[i] = string_text(string_alloc(name));
        if (!strcmp(game_stats.unknown[i], name)) return;
    }
}

edict_t *edict_create(string_t classname) {
    int class = find_class(string_text(classname));
    if (class < 0) { note_unknown(string_text(classname)); return NULL; }
    edict_t *e = edict_alloc();
    if (!e) return NULL;
    e->v.classname = classname;
    game_classes[class].make(&e->v);
    return e;
}

edict_t *edict_create_at(edict_t *e, string_t classname) {
    int class = find_class(string_text(classname));
    if (class < 0) { note_unknown(string_text(classname)); return NULL; }
    SV_UnlinkEdict(e);
    clear(e);
    e->v.classname = classname;
    game_classes[class].make(&e->v);
    return e;
}

edict_t *edict_find(edict_t *after, const char *field, const char *value) {
    static const struct { const char *name; uint16_t offset; } fields[] = {
        {"classname", offsetof(entvars_t, classname)}, {"targetname", offsetof(entvars_t, targetname)},
        {"target", offsetof(entvars_t, target)}, {"globalname", offsetof(entvars_t, globalname)},
        {"netname", offsetof(entvars_t, netname)}, {"message", offsetof(entvars_t, message)},
        {"model", offsetof(entvars_t, model)}, {"noise", offsetof(entvars_t, noise)}};
    int offset = -1;
    for (unsigned i = 0; i < sizeof fields / sizeof *fields; ++i) if (!strcmp(field, fields[i].name)) offset = fields[i].offset;
    if (offset < 0 || !value || !*value) return edict_num(0);
    // A text in the pool is there once: another place in the pool is another text. No need to read it.
    uint32_t length, hash = hash_of(value, &length);
    const char *same = NULL;
    for (struct Text *u = bucket[hash]; u && !same; u = u->next) if (!strcmp(u->text, value)) same = u->text;
    for (int i = edict_index(after) + 1; i < server.count; ++i) {
        edict_t *e = edict_num(i);
        string_t s = *(string_t *)((char *)&e->v + offset);
        if (!s) continue;
        const char *text = string_text(s);
        int pooled = text >= string_pool && text < string_pool + STRING_BYTES;
        if ((pooled ? text == same : !strcmp(text, value)) && !e->free) return e;
    }
    return edict_num(0);
}

// ---- Spawning.

static void hand_over(edict_t *e, char *class, char *key, char *value) {
    KeyValueData kv = {class, key, value, 0};
    server.dll.pfnKeyValue(e, &kv);
}

// Reads one entity, from after its opening brace. Returns the text after its closing brace.
static const char *spawn(const char *s, int world) {
    static char key[256], value[2048], class[64];
    const char *first = s;
    class[0] = 0;
    while ((s = scan_token(s, key, sizeof key)) && !(key[0] == '}' && !key[1])) {
        if (!(s = scan_token(s, value, sizeof value))) break;
        if (!class[0] && !strcmp(key, "classname")) { strncpy(class, value, sizeof class - 1); class[sizeof class - 1] = 0; }
    }
    // The game wants path nodes only to work out a path graph, which here comes ready from a file.
    if (!class[0] || !strncmp(class, "info_node", 9)) return s;
    ++game_stats.entities;
    int make = find_class(class);
    edict_t *e = make < 0 ? NULL : world ? edict_num(0) : edict_alloc();
    if (!e) {
        ++game_stats.skipped;
        if (make < 0) note_unknown(class);
        return s;
    }
    KeyValueData name = {NULL, "classname", class, 0};
    server.dll.pfnKeyValue(e, &name);
    game_classes[make].make(&e->v);
    if (e->free || e->v.flags & FL_KILLME) return s;
    while ((first = scan_token(first, key, sizeof key)) && !(key[0] == '}' && !key[1])) {
        if (!(first = scan_token(first, value, sizeof value))) break;
        for (size_t n = strlen(key); n && key[n - 1] == ' '; --n) key[n - 1] = 0;
        if (!key[0] || !value[0] || !strcmp(key, "wad") || !strcmp(key, "classname")) continue;
        if (!strcmp(key, "angle")) {            // one number: a heading, or up or down
            float angle = (float)atof(value);
            strcpy(key, "angles");
            if (angle >= 0) snprintf(value, sizeof value, "%f %f %f", e->v.angles[0], angle, e->v.angles[2]);
            else strcpy(value, angle == -1 ? "-90 0 0" : angle == -2 ? "90 0 0" : "0 0 0");
        }
        hand_over(e, class, key, value);
    }
    if (server.dll.pfnSpawn(e) == -1 && !(e->v.flags & FL_KILLME)) edict_free(e);
    return s;
}

int game_init(void) {
    if (server.edicts) return 1;
    server.edicts = arena_alloc(MAX_ENTITIES * sizeof(edict_t));
    void *heap = arena_alloc(HEAP_BYTES);
    if (!server.edicts || !heap) return 0;
    memset(server.edicts, 0, MAX_ENTITIES * sizeof(edict_t));
    for (int i = 0; i < MAX_ENTITIES; ++i) server.edicts[i].free = 1;
    pool_init(heap, HEAP_BYTES);
    string_pool = pool_alloc(STRING_BYTES);
    server.globals = &globals;
    globals.pStringBase = no_text;
    globals.maxClients = 1;
    globals.maxEntities = MAX_ENTITIES;
    run_constructors();
    callbacks_connect();
    server.dll.pfnGameInit();
    return 1;
}

void game_prepare(const HlMap *map, const char *name, const char *landmark) {
    server.active = 0;
    if (loaded) server.dll.pfnServerDeactivate();
    loaded = 0;
    for (int i = 0; i < MAX_ENTITIES; ++i) { edict_free(edict_num(i)); edict_num(i)->freetime = 0; }
    memset(&game_stats, 0, sizeof game_stats);
    memset(bucket, 0, sizeof bucket);
    server.map = map;
    server.time = 1;
    server.frametime = 0.1f;
    globals.time = server.time;
    globals.frametime = server.frametime;
    globals.force_retouch = 0;
    globals.serverflags = 0;
    globals.trace_ent = edict_num(0);
    globals.mapname = string_alloc(name);
    globals.startspot = string_alloc(landmark);
    globals.pSaveData = NULL;
    move_init(map, SV_TruePointContents);
    callbacks_new_map();
    models_new_map();
    link_new_map();
    server.count = PLAYER + 1;
    clear(edict_num(0));
    clear(edict_num(PLAYER));
    edict_t *world = edict_num(0);
    world->v.model = string_of(model_get(1)->name);
    world->v.modelindex = 1;
    world->v.solid = SOLID_BSP;
    world->v.movetype = MOVETYPE_PUSH;
}

void game_spawn(void) {
    edict_t *world = edict_num(0);
    char brace[8];
    const char *s = server.map->entities;
    int first = 1;
    while ((s = scan_token(s, brace, sizeof brace))) {
        if (brace[0] != '{') continue;
        if (!(s = spawn(s, first))) break;
        first = 0;
    }
    VectorClear(world->v.origin);
    VectorClear(world->v.angles);
    edict_free_marked();
}

void game_activate(int settle) {
    server.dll.pfnServerActivate(server.edicts, server.count, 1);
    loaded = 1;
    if (settle) for (int i = 0; i < 2; ++i) physics_frame(0.1f);
    else physics_frame(0.001f);
    server.active = 1;
    game_stats.private_bytes = (int)pool_used() - STRING_BYTES;
}
