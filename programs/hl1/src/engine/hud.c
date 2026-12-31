// The display: health, suit, ammunition, weapon choice, pickups, damage, crosshair. All but the crosshair is light added
// to the scene, with the strengths of Valve's cl_dll.
#include "server.h"
#include "../platform/plat.h"
#include "../render/records.h"
#include "../render/sheet.h"
#include "../sound/sound.h"

enum { WEAPONS = 32, AMMOS = 32, PICKUPS = 4, SUIT = 31, NO_AMMO = 255, SELECT_EMPTY = 1 };
enum { HIDE_WEAPONS = 1, HIDE_LIGHT = 2, HIDE_ALL = 4, HIDE_HEALTH = 8 };
enum { BOTTOM = 444, DIGIT = 20 };
enum { DIM = 100, FULL = 255 };
#define ORANGE RGB(255, 160, 0)
#define RED RGB(255, 16, 16)
#define GREEN RGB(0, 160, 0)

// Three places, without leading zeros.
static void number(int x, int y, int value, uint32_t rgb) {
    char name[] = "number_0";
    if (value < 0) value = 0;
    if (value > 999) value = 999;
    for (int size = 100; size; size /= 10, x += DIGIT) {
        if (value < size && size > 1) continue;
        name[7] = (char)('0' + value / size % 10);
        picture_draw(name, x, y, rgb);
    }
}

// ---- What the game told.

typedef struct { char name[32]; uint8_t ammo[2], most[2], slot, position, flags, known; int clip; } Weapon;
static Weapon weapons[WEAPONS];
static int ammo[AMMOS], current, hidden, light_on, light_power, train_speed, geiger;
static struct { char picture[24]; int count; float until; } pickups[PICKUPS];
static uint32_t damage_bits;
static float damage_until;
static float attack[4];                 // how strongly harm comes from ahead, right, behind, left
static int shown_health, shown_power;
static float health_flash, power_flash, ammo_flash, drawn_at;       // since a number changed, falling by 20 a second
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
    pickups[0].until = server.time + 5;
}

static int coord(const uint8_t *d) { return (int16_t)(d[0] | d[1] << 8) / 8; }

static void hurt(const uint8_t *d) {
    vec3_t from = {(float)coord(d + 6), (float)coord(d + 8), (float)coord(d + 10)}, ahead, right, up;
    const edict_t *p = edict_num(PLAYER);
    uint32_t bits = d[2] | d[3] << 8 | d[4] << 16 | (uint32_t)d[5] << 24;
    if (bits) damage_until = server.time + 2;
    damage_bits |= bits;
    if ((!d[0] && !d[1]) || VectorIsNull(from)) return;
    VectorSubtract(from, p->v.origin, from);
    float far = sqrtf(DotProduct(from, from));
    AngleVectors(view_angles, ahead, right, up);
    float front = DotProduct(from, ahead) / far, side = DotProduct(from, right) / far, way[4] = {front, side, -front, -side};
    for (int i = 0; i < 4; ++i) {
        float now = far <= 50 ? 1 : way[i] > 0.3f ? way[i] : 0;
        if (now > attack[i]) attack[i] = now;
    }
}

void hud_message(int kind, const uint8_t *d, int bytes) {
    static const uint8_t least[] = {3, 9, 2, 2, 1, 1, 1, 1, 2, 1, 12, 1, 1, 0};
    if (kind < HUD_MESSAGES || kind > RESET || bytes < least[kind - HUD_MESSAGES]) return;
    switch (kind) {
    case CUR_WEAPON:
        ammo_flash = 200;
        if (d[1] == 255 || !d[1]) { current = 0; break; }
        if (d[1] < WEAPONS) weapons[d[1]].clip = (int8_t)d[2];
        if (d[0] && d[1] < WEAPONS) current = d[1];
        break;
    case WEAPON_LIST: {
        size_t n = strlen((const char *)d) + 1;
        if ((int)n + 8 > bytes || d[n + 6] >= WEAPONS || n > sizeof weapons[0].name) break;
        Weapon *w = &weapons[d[n + 6]];
        int clip = w->known ? w->clip : -1;
        *w = (Weapon){.ammo = {d[n], d[n + 2]}, .most = {d[n + 1], d[n + 3]}, .slot = d[n + 4], .position = d[n + 5], .flags = d[n + 7], .known = 1, .clip = clip};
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
    case RESET: damage_bits = 0; memset(attack, 0, sizeof attack); memset(pickups, 0, sizeof pickups); break;
    }
}

void hud_reset(void) {
    memset(weapons, 0, sizeof weapons);
    memset(ammo, 0, sizeof ammo);
    memset(pickups, 0, sizeof pickups);
    current = hidden = light_on = light_power = train_speed = geiger = chosen = 0;
    damage_bits = 0;
    damage_until = chosen_until = health_flash = power_flash = ammo_flash = 0;
    memset(attack, 0, sizeof attack);
    shown_health = 100;
    shown_power = 0;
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

// How much of a kind of ammunition there is.
static int ammo_bar(int x, int y, int left, int most) {
    enum { WIDE = 20, HIGH = 4 };
    int w = !left || !most ? 0 : left >= most ? WIDE : left * WIDE / most ? left * WIDE / most : 1;
    if (w) light_box(x, y, w, HIGH, GREEN);
    if (w < WIDE) light_box(x + w, y, WIDE - w, HIGH, dimmed(ORANGE, 128));
    return x + WIDE + 5;
}

// The chosen slot with its weapons' pictures; the others with a box for each weapon.
static void draw_choice(void) {
    enum { SIDE = 20, GAP = 5, WIDE = 170, HIGH = 45 };
    char name[40];
    int x = 10, open = weapons[chosen].slot;
    for (int slot = 0; slot < 5; ++slot) {
        int y = 10 + SIDE;
        snprintf(name, sizeof name, "bucket%d", slot + 1);
        picture_draw(name, x, 10, ORANGE);
        for (int position = 0; position < 32; ++position) for (int i = 1; i < SUIT; ++i) {
            if (!has(i) || weapons[i].slot != slot || weapons[i].position != position) continue;
            const Weapon *w = &weapons[i];
            if (slot != open) {
                light_box(x, y, SIDE, SIDE, loaded(i) ? dimmed(ORANGE, 128) : dimmed(RED, 96));
                y += SIDE + GAP;
                continue;
            }
            snprintf(name, sizeof name, "%s_%s", i == chosen ? "w" : "u", short_name(w));
            picture_draw(name, x, y, i == chosen ? ORANGE : loaded(i) ? dimmed(ORANGE, 192) : dimmed(RED, 128));
            if (i == chosen) picture_draw("selection", x, y, ORANGE);
            if (w->ammo[0] < AMMOS && ammo[w->ammo[0]] > 0) {
                int next_x = ammo_bar(x + 10, y, ammo[w->ammo[0]], w->most[0]);
                if (w->ammo[1] < AMMOS) ammo_bar(next_x, y, ammo[w->ammo[1]], w->most[1]);
            }
            y += HIGH + GAP;
        }
        x += (slot == open ? WIDE : SIDE) + GAP;
    }
}

static void draw_ammo(void) {
    const Weapon *w = &weapons[current];
    char name[40];
    if (!has(current)) return;
    uint32_t rgb = dimmed(ORANGE, ammo_flash > DIM ? (int)ammo_flash : DIM);
    if (w->ammo[0] < AMMOS) {
        int left = ammo[w->ammo[0]];
        snprintf(name, sizeof name, "a_%s", short_name(w));
        picture_draw(name, 608, BOTTOM, rgb);
        number(544, BOTTOM, left, rgb);
        if (w->clip >= 0) {
            picture_draw("divider", 536, BOTTOM - 8, rgb);
            number(470, BOTTOM, w->clip, rgb);
        }
    }
    if (w->ammo[1] < AMMOS && ammo[w->ammo[1]] > 0) {
        snprintf(name, sizeof name, "b_%s", short_name(w));
        picture_draw(name, 608, BOTTOM - 36, rgb);
        number(544, BOTTOM - 36, ammo[w->ammo[1]], rgb);
    }
}

static void draw_damage(float seconds) {
    static const struct { uint32_t bits; const char *name; } kinds[] = {
        {1 << 17, "dmg_poison"}, {1 << 20, "dmg_chem"}, {1 << 4 | 1 << 22, "dmg_cold"}, {1 << 14, "dmg_drown"},
        {1 << 3 | 1 << 21, "dmg_heat"}, {1 << 16, "dmg_gas"}, {1 << 18, "dmg_rad"}, {1 << 8, "dmg_shock"}};
    static const struct { char name[8]; int16_t x, y; } marks[4] = {{"pain_0", 256, 96}, {"pain_1", 416, 176}, {"pain_2", 256, 336}, {"pain_3", 176, 176}};
    for (int i = 0; i < 4; ++i) {
        if (attack[i] <= 0.4f) { attack[i] = 0; continue; }
        uint32_t rgb = RGB((uint32_t)(255 * (attack[i] > 0.5f ? attack[i] : 0.5f)), 0, 0);
        if (i & 1) picture_turned(marks[i].name, marks[i].x, marks[i].y, rgb); else picture_draw(marks[i].name, marks[i].x, marks[i].y, rgb);
        attack[i] -= seconds * 2;
    }
    int glow = (int)(fabsf(sinf(server.time * 2)) * 255);
    if (server.time >= damage_until && glow < 40) damage_bits = 0;
    for (unsigned i = 0, y = 360; i < sizeof kinds / sizeof *kinds && y > 100; ++i)
        if (damage_bits & kinds[i].bits) { picture_draw(kinds[i].name, 8, (int)y, dimmed(ORANGE, glow)); y -= 68; }
}

// Falls by 20 a second; a change sets it to 100.
static void flash(float *strength, int *shown, int now, float seconds) {
    *strength = *shown != now ? 100 : *strength > seconds * 20 ? *strength - seconds * 20 : 0;
    *shown = now;
}

void hud_draw(int crosshair) {
    const edict_t *p = edict_num(PLAYER);
    char name[40];
    float seconds = server.time > drawn_at ? server.time - drawn_at : 0;
    drawn_at = server.time;
    ammo_flash -= ammo_flash > 0 ? seconds * 20 : 0;
    if (hidden & HIDE_ALL || !p->pvPrivateData || valid_edict(view_entity)) return;
    draw_damage(seconds);
    if (!(owned() >> SUIT & 1)) return;
    if (!(hidden & HIDE_HEALTH)) {
        int health = p->v.health <= 0 ? 0 : p->v.health < 1 ? 1 : (int)p->v.health, power = (int)p->v.armorvalue;
        flash(&health_flash, &shown_health, health, seconds);
        flash(&power_flash, &shown_power, power, seconds);
        uint32_t rgb = dimmed(health > 25 ? ORANGE : RGB(250, 0, 0), health <= 15 ? FULL : DIM + (int)(health_flash * 1.28f));
        picture_draw("cross", 12, BOTTOM - 4, rgb);
        number(48, BOTTOM, health, rgb);
        rgb = dimmed(ORANGE, DIM + (int)(power_flash * 1.28f));
        picture_draw("suit_empty", 128, BOTTOM - 8, rgb);
        if (power > 0) picture_cut("suit_full", 128, BOTTOM - 8, rgb, 0, power > 100 ? 0 : 40 * (100 - power) / 100);
        number(172, BOTTOM, power, rgb);
    }
    if (!(hidden & HIDE_LIGHT)) {
        uint32_t rgb = dimmed(light_power < 20 ? RED : ORANGE, light_on ? 225 : DIM);
        picture_draw("flash_empty", 584, 16, rgb);
        if (light_power > 0) picture_cut("flash_full", 584, 16, rgb, 32 * (100 - light_power) / 100, 0);
        if (light_on) picture_draw("flash_beam", 618, 16, rgb);
    }
    if (train_speed) {
        static const char *const speeds[] = {"train_stop", "train_forward1", "train_forward2", "train_forward3", "train_back"};
        picture_draw(speeds[(train_speed - 1) % 5], 284, 390, ORANGE);
    }
    if (!(hidden & HIDE_WEAPONS) && p->v.health > 0) {
        draw_ammo();
        if (crosshair && has(current)) {
            snprintf(name, sizeof name, "c_%s", short_name(&weapons[current]));
            picture_solid(name, SCREEN_W / 2 - 12, SCREEN_H / 2 - 12, ORANGE);
        }
        if (hud_choosing()) draw_choice();
    }
    for (int i = 0, y = 320; i < PICKUPS; ++i) {
        if (!pickups[i].picture[0] || server.time > pickups[i].until) continue;
        int wide = pickups[i].picture[0] == 'w' ? 170 : pickups[i].picture[0] == 'i' ? 44 : 24;
        float left = (pickups[i].until - server.time) * 80;
        uint32_t rgb = dimmed(ORANGE, left < FULL ? (int)left : FULL);
        picture_draw(pickups[i].picture, 628 - wide, y, rgb);
        if (pickups[i].count) number(540, y, pickups[i].count, rgb);
        y -= wide > 24 && i + 1 < PICKUPS && pickups[i + 1].picture[0] != 'w' ? 34 : 50;
    }
}
