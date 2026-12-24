// What the game code may know about models: bounds of brush models, frames
// of sprites, and the sequences of monsters.
#include "server.h"
#include "../core/assets.h"
#include "studio.h"
#include "../render/figure.h"
#include "../render/sprite.h"

enum { MAX_MODELS = 1024 };
static Model models[MAX_MODELS];
static int count, first_other;      // models after the map's own ones

Model *model_get(int index) { return index > 0 && index < count ? &models[index] : NULL; }

int model_figure(Model *m) {
    if (!m->figure) { int found = m->type == MODEL_STUDIO ? figure_find(m->name) : -1; m->figure = found < 0 ? -1 : found + 1; }
    return m->figure < 0 ? -1 : m->figure - 1;
}
int model_sprite(Model *m) {
    if (!m->sprite) { int found = m->type == MODEL_SPRITE ? sprite_find(m->name) : -1; m->sprite = found < 0 ? -1 : found + 1; }
    return m->sprite < 0 ? -1 : m->sprite - 1;
}

int model_index(const char *name) {
    if (name[0] == '*') {
        int i = atoi(name + 1) + 1;
        return i > 1 && i < first_other ? i : 0;
    }
    if (count > 1 && !strcasecmp(models[1].name, name)) return 1;       // the map itself
    for (int i = first_other; i < count; ++i) if (!strcasecmp(models[i].name, name)) return i;
    return 0;
}

int model_precache(const char *name) {
    int i = model_index(name);
    if (i || name[0] == '*' || !name[0]) return i;
    if (count >= MAX_MODELS) return 0;
    size_t n = strlen(name);
    Model *m = &models[count];
    memset(m, 0, sizeof *m);
    m->name = string_text(string_alloc(name));
    m->type = n > 4 && !strcasecmp(name + n - 4, ".spr") ? MODEL_SPRITE : MODEL_STUDIO;
    m->frames = 1;
    if (m->type == MODEL_SPRITE) m->frames = sprite_frames(model_sprite(m));
    return count++;
}

// The animation tables, in flash. The game code only reads them.
void *model_tables(int index) {
    const Model *m = model_get(index);
    char path[96];
    if (!m || m->type != MODEL_STUDIO) return NULL;
    const char *name = strrchr(m->name, '/');
    snprintf(path, sizeof path, "models/%s", name ? name + 1 : m->name);
    char *dot = strrchr(path, '.');
    if (!dot || dot - path > (int)sizeof path - 5) return NULL;
    strcpy(dot, ".hls");
    return (void *)asset_find(path, NULL);
}

void models_new_map(void) {
    char name[64];
    sprites_new_map();
    count = 1;
    for (int i = 0; i < (int)server.map->count[SEC_SUBMODELS] && count < MAX_MODELS; ++i, ++count) {
        const HlSubmodel *from = &server.map->submodels[i];
        Model *m = &models[count];
        memset(m, 0, sizeof *m);
        if (i) snprintf(name, sizeof name, "*%d", i);
        else snprintf(name, sizeof name, "maps/%s.bsp", string_text(server.globals->mapname));
        m->name = string_text(string_alloc(name));
        m->submodel = i;
        m->frames = 1;
        VectorCopy(from->mins, m->mins);
        VectorCopy(from->maxs, m->maxs);
    }
    first_other = count;
}
