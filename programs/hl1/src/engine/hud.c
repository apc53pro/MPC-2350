// The display: health, suit, ammunition, weapon choice, pickups, damage, crosshair.
#include "server.h"
#include "../platform/plat.h"
#include "../render/records.h"
#include "../render/sheet.h"
#include "../sound/sound.h"

enum { WEAPONS = 32, AMMOS = 32, PICKUPS = 4, SUIT = 31, NO_AMMO = 255, SELECT_EMPTY = 1 };
enum { HIDE_WEAPONS = 1, HIDE_LIGHT = 2, HIDE_ALL = 4, HIDE_HEALTH = 8 };
enum { BOTTOM = 444, DIGIT = 20 };

// Three places, without leading zeros.
static void number(int x, int y, int value, int red) {
    char name[16];
    if (value < 0) value = 0;
    if (value > 999) value = 999;
    for (int size = 100; size; size /= 10, x += DIGIT) {
        if (value < size && size > 1) continue;
        strcpy(name, red ? "red_number_0" : "number_0");
        name[strlen(name) - 1] = (char)('0' + value / size % 10);
        picture_draw(name, x, y);
    }
}

// ---- What the game told.

typedef struct { char name[32]; uint8_t ammo[2], slot, position, flags, known; int clip; } Weapon;
static Weapon weapons[WEAPONS];
static int ammo[AMMOS], current, hidden, light_on, light_power, train_speed, geiger;
static struct { char picture[24]; int count; float until; } pickups[PICKUPS];
static uint32_t damage_bits;
static float damage_until, hurt_until;
static uint8_t hurt_side[4];
static int chosen;
static float chosen_until;

enum { CUR_WEAPON = HUD_MESSAGES, WEAPON_LIST, AMMO_X, AMMO_PICKUP, WEAPON_PICKUP, ITEM_PICKUP, HIDE, FOV, FLASHLIGHT, FLASH_POWER, DAMAGE, TRAIN, GEIGER, RESET };
static const char *const names[] = {"CurWeapon", "WeaponList", "AmmoX", "AmmoPickup", "WeapPickup", "ItemPickup", "HideWeapon", "SetFOV",
                                    "Flashlight", "FlashBat", "Damage", "Train", "Geiger", "ResetHUD"};

int hud_message_number(const char *name) {
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) if (!strcmp(name, names[i])) return HUD_MESSAGES + (int)i;
    return 0;
}

static const char *short_name(const Weapon *w) { return strncmp(w->name, "weapon_", 7) ? w->name : w->name + 7; }

static void picked(const char *prefix, const char *name, int count) {
    for (int i = PICKUPS - 1; i > 0; --i) pickups[i] = pickups[i - 1];
    snprintf(pickups[0].picture, sizeof pickups[0].picture, "%s%.18s", prefix, name);
    pickups[0].count = count;
    pickups[0].until = server.time + 4;
}

static int coord(const uint8_t *d) { return (int16_t)(d[0] | d[1] << 8) / 8; }

static void hurt(const uint8_t *d) {
    vec3_t from = {(float)coord(d + 6), (float)coord(d + 8), (float)coord(d + 10)}, ahead, right, up;
    const edict_t *p = edict_num(PLAYER);
    damage_bits = d[2] | d[3] << 8 | d[4] << 16 | (uint32_t)d[5] << 24;
    if (damage_bits) damage_until = server.time + 2;
    memset(hurt_side, 0, sizeof hurt_side);
    if ((!d[0] && !d[1]) || VectorIsNull(from)) return;
    VectorSubtract(from, p->v.origin, from);
    float far = sqrtf(DotProduct(from, from));
    AngleVectors(view_angles, ahead, right, up);
    if (far < 50) memset(hurt_side, 1, sizeof hurt_side);
    else {
        float front = DotProduct(from, ahead) / far, side = DotProduct(from, right) / far;
        hurt_side[0] = front > 0.3f; hurt_side[1] = side > 0.3f; hurt_side[2] = front < -0.3f; hurt_side[3] = side < -0.3f;
    }
    hurt_until = server.time + 0.7f;
}

void hud_message(int kind, const uint8_t *d, int bytes) {
    static const uint8_t least[] = {3, 9, 2, 2, 1, 1, 1, 1, 2, 1, 12, 1, 1, 0};
    if (kind < HUD_MESSAGES || kind > RESET || bytes < least[kind - HUD_MESSAGES]) return;
    switch (kind) {
    case CUR_WEAPON:
        if (d[1] == 255 || !d[1]) { current = 0; break; }
        if (d[1] < WEAPONS) weapons[d[1]].clip = (int8_t)d[2];
        if (d[0] && d[1] < WEAPONS) current = d[1];
        break;
    case WEAPON_LIST: {
        size_t n = strlen((const char *)d) + 1;
        if ((int)n + 8 > bytes || d[n + 6] >= WEAPONS || n > sizeof weapons[0].name) break;
        Weapon *w = &weapons[d[n + 6]];
        int clip = w->known ? w->clip : -1;
        *w = (Weapon){.ammo = {d[n], d[n + 2]}, .slot = d[n + 4], .position = d[n + 5], .flags = d[n + 7], .known = 1, .clip = clip};
        strcpy(w->name, (const char *)d);
        break;
    }
    case AMMO_X: if (d[0] < AMMOS) ammo[d[0]] = d[1]; break;
    case AMMO_PICKUP:
        for (int i = 1; i < WEAPONS; ++i) for (int k = 0; k < 2; ++k)
            if (weapons[i].known && weapons[i].ammo[k] == d[0]) { picked(k ? "b_" : "a_", short_name(&weapons[i]), d[1]); return; }
        break;
    case WEAPON_PICKUP: if (d[0] < WEAPONS && weapons[d[0]].known) picked("w_", short_name(&weapons[d[0]]), 0); break;
    case ITEM_PICKUP: picked("", (const char *)d, 0); break;
    case HIDE: hidden = d[0]; break;
    case FOV: view_fov = d[0] ? d[0] : 90; break;
    case FLASHLIGHT: light_on = d[0]; light_power = d[1]; break;
    case FLASH_POWER: light_power = d[0]; break;
    case DAMAGE: hurt(d); break;
    case TRAIN: train_speed = d[0]; break;
    case GEIGER: geiger = d[0]; break;
    case RESET: damage_until = hurt_until = 0; memset(pickups, 0, sizeof pickups); break;
    }
}

void hud_reset(void) {
    memset(weapons, 0, sizeof weapons);
    memset(ammo, 0, sizeof ammo);
    memset(pickups, 0, sizeof pickups);
    current = hidden = light_on = light_power = train_speed = geiger = chosen = 0;
    damage_until = hurt_until = chosen_until = 0;
    view_fov = 90;
    held_weapon = (HeldWeapon){0, 0, 0};
}

// The counter ticks faster the nearer the source is.
void hud_geiger(float seconds) {
    static const char *const ticks[6] = {"player/geiger1.wav", "player/geiger2.wav", "player/geiger3.wav", "player/geiger4.wav", "player/geiger5.wav", "player/geiger6.wav"};
    float range = (float)geiger * 4;
    if (geiger <= 0 || range >= 800) return;
    float rate = 2 + 28 * (1 - range / 800) * (1 - range / 800);        // a second
    if ((float)random_long(0, 9999) < rate * seconds * 10000)
        sound_play(PLAYER, SOUND_AUTO, ticks[range > 400 ? random_long(0, 1) : range > 150 ? random_long(1, 3) : random_long(3, 5)], NULL, 0.35f, 0, 0, 100);
}

// ---- Choosing a weapon.

static uint32_t owned(void) { return (uint32_t)edict_num(PLAYER)->v.weapons; }
static int may_choose(void) { return owned() >> SUIT & 1 && !(hidden & (HIDE_WEAPONS | HIDE_ALL)) && edict_num(PLAYER)->v.health > 0; }
static int has(int i) { return i > 0 && i < SUIT && weapons[i].known && owned() >> i & 1; }
static int loaded(int i) {
    const Weapon *w = &weapons[i];
    if (w->flags & SELECT_EMPTY || w->ammo[0] == NO_AMMO || w->clip > 0) return 1;
    return (w->ammo[0] < AMMOS && ammo[w->ammo[0]] > 0) || (w->ammo[1] < AMMOS && ammo[w->ammo[1]] > 0);
}
static int order(int i) { return weapons[i].slot * 32 + weapons[i].position; }

// The next weapon after an order number, going up or down and around. slot: only that one, or -1.
static int next(int from, int step, int slot) {
    int best = 0, first = 0;
    for (int i = 1; i < SUIT; ++i) {
        if (!has(i) || !loaded(i) || (slot >= 0 && weapons[i].slot != slot)) continue;
        int o = order(i) * step;
        if (o > from * step && (!best || o < order(best) * step)) best = i;
        if (!first || o < order(first) * step) first = i;
    }
    return best ? best : first;
}

static void choose(int i) {
    if (!i) { sound_play(PLAYER, SOUND_AUTO, "common/wpn_denyselect.wav", NULL, 0.5f, 0, 0, 100); return; }
    sound_play(PLAYER, SOUND_AUTO, hud_choosing() ? "common/wpn_moveselect.wav" : "common/wpn_hudon.wav", NULL, 0.5f, 0, 0, 100);
    chosen = i;
    chosen_until = server.time + 4;
}

int hud_choosing(void) { return chosen && server.time < chosen_until; }
void hud_slot(int slot) {
    if (!may_choose()) return;
    int same = hud_choosing() && weapons[chosen].slot == slot;
    choose(next(same ? order(chosen) : slot * 32 - 1, 1, slot));
}
void hud_step(int steps) {
    if (!may_choose() || !steps) return;
    choose(next(hud_choosing() ? order(chosen) : current ? order(current) : -1, steps > 0 ? 1 : -1, -1));
}
const char *hud_choose(void) {
    int i = hud_choosing() ? chosen : 0;
    chosen = 0;
    if (!has(i)) return NULL;
    sound_play(PLAYER, SOUND_AUTO, "common/wpn_select.wav", NULL, 0.5f, 0, 0, 100);
    return weapons[i].name;
}

// ---- Drawing.

static void draw_choice(void) {
    char name[40];
    int y = 40;
    for (int slot = 0; slot < 5; ++slot) {
        snprintf(name, sizeof name, "bucket%d", slot + 1);
        picture_draw(name, 16 + slot * 24, 12);
    }
    int slot = weapons[chosen].slot;
    for (int position = 0; position < 32 && y < 300; ++position) for (int i = 1; i < SUIT; ++i) {
        if (!has(i) || weapons[i].slot != slot || weapons[i].position != position) continue;
        snprintf(name, sizeof name, "%s_%s", i == chosen ? "w" : "u", short_name(&weapons[i]));
        if (loaded(i)) picture_draw(name, 16, y); else picture_red(name, 16, y);
        y += 50;
    }
}

static void draw_ammo(void) {
    const Weapon *w = &weapons[current];
    char name[40];
    if (!has(current)) return;
    if (w->ammo[0] < AMMOS) {
        int left = ammo[w->ammo[0]];
        snprintf(name, sizeof name, "a_%s", short_name(w));
        picture_draw(name, 608, BOTTOM);
        number(544, BOTTOM, left, !left && w->clip <= 0);
        if (w->clip >= 0) {
            picture_draw("divider", 536, BOTTOM - 8);
            number(470, BOTTOM, w->clip, !left && !w->clip);
        }
    }
    if (w->ammo[1] < AMMOS && ammo[w->ammo[1]] > 0) {
        snprintf(name, sizeof name, "b_%s", short_name(w));
        picture_draw(name, 608, BOTTOM - 36);
        number(544, BOTTOM - 36, ammo[w->ammo[1]], 0);
    }
}

static void draw_damage(void) {
    static const struct { uint32_t bits; const char *name; } kinds[] = {
        {1 << 17, "dmg_poison"}, {1 << 20, "dmg_chem"}, {1 << 4 | 1 << 22, "dmg_cold"}, {1 << 14, "dmg_drown"},
        {1 << 3 | 1 << 21, "dmg_heat"}, {1 << 16, "dmg_gas"}, {1 << 18, "dmg_rad"}, {1 << 8, "dmg_shock"}};
    // A bar on the side the harm came from: ahead, right, behind, left.
    static const int16_t bars[4][4] = {{260, 130, 380, 140}, {460, 180, 470, 300}, {260, 340, 380, 350}, {170, 180, 180, 300}};
    if (server.time < hurt_until) for (int i = 0; i < 4; ++i) {
        if (!hurt_side[i]) continue;
        const int16_t *b = bars[i];
        ScreenVert v[4] = {{b[0], b[1], 0, 1, 0, 0}, {b[2], b[1], 0, 1, 0, 0}, {b[2], b[3], 0, 1, 0, 0}, {b[0], b[3], 0, 1, 0, 0}};
        rec_all_visible();
        rec_polygon(v, 4, NULL, 0x0000e0, NULL);
    }
    if (server.time < damage_until) for (unsigned i = 0, y = 360; i < sizeof kinds / sizeof *kinds && y > 100; ++i)
        if (damage_bits & kinds[i].bits) { picture_draw(kinds[i].name, 8, (int)y); y -= 68; }
}

void hud_draw(int crosshair) {
    const edict_t *p = edict_num(PLAYER);
    char name[40];
    if (hidden & HIDE_ALL || !p->pvPrivateData || valid_edict(view_entity)) return;
    draw_damage();
    if (!(owned() >> SUIT & 1)) return;
    if (!(hidden & HIDE_HEALTH)) {
        int health = p->v.health <= 0 ? 0 : p->v.health < 1 ? 1 : (int)p->v.health, low = health < 25;
        picture_draw(low ? "red_cross" : "cross", 12, BOTTOM - 4);
        number(48, BOTTOM, health, low);
        float power = p->v.armorvalue > 100 ? 100 : p->v.armorvalue;
        picture_draw("suit_empty", 128, BOTTOM - 8);
        if (power > 0) picture_part("suit_full", 128, BOTTOM - 8, power * 0.01f);
        number(172, BOTTOM, (int)p->v.armorvalue, 0);
    }
    if (!(hidden & HIDE_LIGHT)) {
        picture_draw("flash_empty", 584, 16);
        if (light_power > 0) picture_part("flash_full", 584, 16, (float)light_power * 0.01f);
        if (light_on) picture_draw("flash_beam", 618, 16);
    }
    if (train_speed) {
        static const char *const speeds[] = {"train_stop", "train_forward1", "train_forward2", "train_forward3", "train_back"};
        picture_draw(speeds[(train_speed - 1) % 5], 284, 390);
    }
    if (!(hidden & HIDE_WEAPONS) && p->v.health > 0) {
        draw_ammo();
        if (crosshair && has(current)) {
            snprintf(name, sizeof name, "c_%s", short_name(&weapons[current]));
            picture_draw(name, SCREEN_W / 2 - 12, SCREEN_H / 2 - 12);
        }
        if (hud_choosing()) draw_choice();
    }
    for (int i = 0, y = 320; i < PICKUPS; ++i) {
        if (!pickups[i].picture[0] || server.time > pickups[i].until) continue;
        int wide = pickups[i].picture[0] == 'w' ? 170 : pickups[i].picture[0] == 'i' ? 44 : 24;
        picture_draw(pickups[i].picture, 628 - wide, y);
        if (pickups[i].count) number(540, y, pickups[i].count, 0);
        y -= wide > 24 && i + 1 < PICKUPS && pickups[i + 1].picture[0] != 'w' ? 34 : 50;
    }
}
