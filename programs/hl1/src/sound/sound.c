#include "sound.h"
#include "../core/assets.h"
#include "../platform/plat.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { CHANNELS = 64, VOICES = 24, RING = 4096, MARGIN = 64, RATE = 11025 };
enum { BLOCK = 132, IN_BLOCK = 256, PIECE_BLOCKS = 62, PIECE = PIECE_BLOCKS * BLOCK, PIECES = 32, READS = 1, SQUEEZE = 512 };
#define SPEECH "/hl/speech.bin"

typedef struct { uint32_t name, first, samples; int32_t loop; uint16_t rate, card; } Sound;
typedef struct { uint16_t sound; uint8_t pitch, volume, start, end, squeeze, zero; } Word;

typedef struct {
    uint8_t used, ended, placed, kind, started; // kind: the game's channel; started: the mixer knows of it
    int16_t entity, voice;                      // voice: -1 while nobody can hear it
    int id;                                     // the sound, or 0x10000 + the sentence
    float place[3], volume, falloff, left, right;
    int pitch;
    const Word *word;                           // the next one of a sentence
    int words;
    // Unpacking.
    const Sound *sound;                         // NULL between words
    const uint8_t *block;                       // NULL: look it up again
    uint32_t at, stop, keep, step, phase;       // step, phase: 65536 is one sample
    int value, index, before, loud;             // loud: 256 is normal
    // The ring.
    uint32_t written, played, last, quiet;      // quiet: silence is written up to here
} Channel;

struct SoundStats sound_stats;
static Channel channels[CHANNELS];
static volatile PlatVoice voices[VOICES + 1];        // the last one is the music's
float sound_volume = 1, music_volume = 1;
static int16_t rings[VOICES][RING];
static uint8_t taken[VOICES];
static uint8_t pieces[PIECES][PIECE + 4] __attribute__((aligned(4)));      // of the speech file
static struct { int piece; uint32_t used; } held[PIECES];
static uint32_t now, before_us, speech_bytes;
static int reads_left, ready;
static const uint8_t *table, *sentences, *blocks;

static const int16_t steps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73,
    80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
    963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
    7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t moves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

#define WORD_AT(from, at) (*(const uint32_t *)((from) + (at)))
static const Sound *sound_at(int i) { return (const Sound *)(table + 12) + i; }

void sound_init(void) {
    uint32_t head[2];
    if (ready) return;
    ready = -1;
    table = asset_find("sounds.tab", NULL);
    sentences = asset_find("sentences.tab", NULL);
    blocks = asset_find("sounds.bin", NULL);
    if (!table || !sentences || !blocks) return;
    for (int i = 0; i < PIECES; ++i) held[i].piece = -1;
    // Speech of another build would be noise.
    if (plat_file_size(SPEECH, &speech_bytes) || plat_file_read(SPEECH, head, 0, sizeof head) ||
        memcmp(head, "HLSP", 4) || head[1] != WORD_AT(table, 8)) speech_bytes = 0;
    if (plat_audio(voices, VOICES + 1) >= 0) ready = 1;
}

// ---- Unpacking.

static const uint8_t *block_of(const Sound *s, uint32_t n) {
    n += s->first;
    if (!s->card) return blocks + n * BLOCK;
    int piece = (int)((n + 1) / PIECE_BLOCKS), oldest = 0;      // the file's head fills its first block
    uint32_t at = (uint32_t)piece * PIECE, bytes = speech_bytes > at ? speech_bytes - at : 0;
    for (int i = 0; i < PIECES; ++i) {
        if (held[i].piece == piece) { held[i].used = now; return pieces[i] + (n + 1) % PIECE_BLOCKS * BLOCK; }
        if (held[i].used < held[oldest].used) oldest = i;
    }
    if (reads_left <= 0) { ++sound_stats.waiting; return NULL; }
    --reads_left;
    ++sound_stats.reads;
    held[oldest].piece = -1;
    if (bytes > PIECE) bytes = PIECE;
    if (plat_file_read(SPEECH, pieces[oldest], at, bytes)) { speech_bytes = 0; return NULL; }
    held[oldest].piece = piece;
    held[oldest].used = now;
    return pieces[oldest] + (n + 1) % PIECE_BLOCKS * BLOCK;
}

static inline int unpack(const uint8_t *block, uint32_t at, int *value, int *index) {
    int code = block[4 + (at >> 1)] >> (at & 1) * 4 & 15, step = steps[*index], change = step >> 3, v;
    if (code & 4) change += step;
    if (code & 2) change += step >> 1;
    if (code & 1) change += step >> 2;
    v = code & 8 ? *value - change : *value + change;
    v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
    int i = *index + moves[code & 7];
    *index = i < 0 ? 0 : i > 88 ? 88 : i;
    return *value = v;
}

// Makes the sound ready to unpack at c->at. 0: its data is not here yet.
static int enter(Channel *c) {
    const uint8_t *b = block_of(c->sound, c->at / IN_BLOCK);
    if (!b) return 0;
    c->block = b;
    c->value = *(const int16_t *)b;
    c->index = b[2] > 88 ? 88 : b[2];
    for (uint32_t i = 0; i < c->at % IN_BLOCK; ++i) unpack(b, i, &c->value, &c->index);
    return 1;
}

static void next_word(Channel *c) {
    const Word *w = c->word++;
    const Sound *s = sound_at(w->sound);
    --c->words;
    if (s->card && !speech_bytes) return;
    c->sound = s;
    c->block = NULL;
    c->at = s->samples / 100 * w->start;
    c->stop = w->end >= 100 ? s->samples : s->samples / 100 * w->end;
    c->keep = SQUEEZE * (100u - w->squeeze) / 100;
    c->step = (uint32_t)((float)s->rate * (float)w->pitch * (65536.0f / (RATE * 100)) + 0.5f);
    if (!c->step) c->step = 1;
    c->phase = 65536;
    c->before = 0;
    c->loud = w->volume * 256 / 100;
}

// The channel's next samples. Fewer if it has ended or waits for the card.
HL_HOT static int make(Channel *c, int16_t *out, int count) {
    int made = 0;
    while (made < count) {
        if (!c->sound) {
            if (!c->words) { c->ended = 1; break; }
            next_word(c);
            continue;
        }
        if (c->at >= c->stop) {
            if (c->id < 0x10000 && c->sound->loop >= 0) { c->at = (uint32_t)c->sound->loop; c->block = NULL; }
            else c->sound = NULL;
            continue;
        }
        if (c->at % SQUEEZE >= c->keep) { c->at += SQUEEZE - c->at % SQUEEZE; c->block = NULL; continue; }
        if (!c->block && !enter(c)) break;
        uint32_t in = c->at % IN_BLOCK, run = IN_BLOCK - in, left = c->stop - c->at, keep = c->keep - c->at % SQUEEZE;
        if (run > left) run = left;
        if (run > keep) run = keep;
        const uint8_t *b = c->block;
        int value = c->value, index = c->index;
        if (c->step == 65536) {
            if (run > (uint32_t)(count - made)) run = (uint32_t)(count - made);
            for (uint32_t i = 0; i < run; ++i) out[made++] = (int16_t)(unpack(b, in + i, &value, &index) * c->loud >> 8);
        } else {
            // before and value are neighbors; phase says how far between them.
            uint32_t i = 0;
            for (; made < count; c->phase += c->step) {
                while (c->phase >= 65536 && i < run) { c->before = value; unpack(b, in + i++, &value, &index); c->phase -= 65536; }
                if (c->phase >= 65536) break;
                int v = c->before + ((value - c->before) * (int)(c->phase >> 4) >> 12);
                v = v * c->loud >> 8;
                out[made++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            run = i;
        }
        c->value = value;
        c->index = index;
        c->at += run;
        if (c->at % IN_BLOCK == 0) c->block = NULL;
    }
    return made;
}

// ---- Channels.

static void leave_voice(Channel *c) {
    if (c->voice < 0) return;
    ++voices[c->voice].stop;
    taken[c->voice] = 0;
    c->voice = -1;
}
static void end(Channel *c) { leave_voice(c); c->used = 0; }
static int loops(const Channel *c) { return c->id < 0x10000 && sound_at(c->id)->loop >= 0; }
static float loudness(const Channel *c) { return c->left > c->right ? c->left : c->right; }

void sound_quiet(void) { for (int i = 0; i < CHANNELS; ++i) if (channels[i].used) end(&channels[i]); }

static void music_stop(void);
void sound_pause(void) { music_stop(); for (int i = 0; i < CHANNELS; ++i) if (channels[i].used && channels[i].voice >= 0) leave_voice(&channels[i]); }

// Back to the start.
static void rewind_channel(Channel *c) {
    static Word one[CHANNELS];                  // a plain sound is a sentence of one word
    if (c->id >= 0x10000) {
        const uint8_t *s = sentences + WORD_AT(sentences, 8 + 4 * (c->id - 0x10000));
        c->words = (int)WORD_AT(s, 4);
        c->word = (const Word *)(s + 8);
    } else {
        Word *w = &one[c - channels];
        *w = (Word){.sound = (uint16_t)c->id, .pitch = 100, .volume = 100, .end = 100};
        c->words = 1;
        c->word = w;
    }
    c->sound = NULL;
    c->ended = 0;
}

static int find(const char *name) {
    if (*name == '!') {
        int count = (int)WORD_AT(sentences, 4), n = name[1] >= '0' && name[1] <= '9' ? atoi(name + 1) : -1;
        if (n >= 0) return n < count ? 0x10000 + n : -1;
        for (int i = 0; i < count; ++i)
            if (!strcasecmp(name + 1, (const char *)sentences + WORD_AT(sentences, WORD_AT(sentences, 8 + 4 * i)))) return 0x10000 + i;
        return -1;
    }
    if (*name == '*') ++name;
    int low = 0, high = (int)WORD_AT(table, 4) - 1;
    while (low <= high) {
        int middle = (low + high) / 2, order = strcasecmp(name, (const char *)table + sound_at(middle)->name);
        if (!order) return middle;
        if (order < 0) high = middle - 1; else low = middle + 1;
    }
    return -1;
}

void sound_play(int entity, int channel, const char *name, const float *place, float volume, float falloff, int flags, int pitch) {
    if (ready <= 0 || !name || !*name) return;
    int id = find(name);
    if (id < 0) { ++sound_stats.unknown; return; }
    Channel *c, *spare = NULL;
    for (c = channels; c < channels + CHANNELS; ++c) {
        if (!c->used) { if (!spare) spare = c; continue; }
        if (c->entity != entity || c->kind != channel) continue;
        if (flags & (SOUND_STOP | SOUND_VOLUME | SOUND_PITCH)) {
            if (c->id != id && !(id >= 0x10000 && c->id >= 0x10000)) continue;
            if (flags & SOUND_STOP) { end(c); return; }
            if (flags & SOUND_VOLUME) c->volume = volume;
            if (flags & SOUND_PITCH) c->pitch = pitch;
            return;
        }
        if (channel == SOUND_AUTO || channel == SOUND_STATIC) continue;
        end(c);                                 // one sound at a time on the others
        if (!spare) spare = c;
    }
    if (flags & SOUND_STOP || !spare) return;
    c = spare;
    memset(c, 0, sizeof *c);
    c->used = 1;
    c->entity = (int16_t)entity;
    c->kind = (uint8_t)channel;
    c->voice = -1;
    c->id = id;
    c->volume = volume;
    c->falloff = falloff;
    c->pitch = pitch > 0 ? pitch : 100;
    if (place) { c->placed = 1; memcpy(c->place, place, sizeof c->place); }
    rewind_channel(c);
}

static void hear(Channel *c, const float eye[3], const float right[3], int listener) {
    float loud = c->volume * 0.7f * sound_volume, side = 0;    // some room for several at once
    if (c->entity != listener || c->placed) {
        float d[3] = {c->place[0] - eye[0], c->place[1] - eye[1], c->place[2] - eye[2]};
        float far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        loud *= 1 - far * c->falloff * (1.0f / 1000);
        if (c->falloff > 0 && far > 1) side = (d[0] * right[0] + d[1] * right[1] + d[2] * right[2]) / far;
    }
    if (loud < 0) loud = 0;
    c->left = loud * (1 - side);
    c->right = loud * (1 + side);
}

static int idle(int v) {
    return !taken[v] && voices[v].seen_start == voices[v].start && voices[v].seen_stop == voices[v].stop && voices[v].state != 1;
}

static int find_voice(const Channel *c) {
    Channel *weakest = NULL;
    for (int v = 0; v < VOICES; ++v) if (idle(v)) return v;
    for (Channel *o = channels; o < channels + CHANNELS; ++o)
        if (o->used && o->voice >= 0 && (!weakest || loudness(o) < loudness(weakest))) weakest = o;
    if (weakest && loudness(weakest) < loudness(c)) { if (loops(weakest)) leave_voice(weakest); else end(weakest); }
    return -1;                                  // it fades out first
}

// Fills the ring up to the place being played.
static void pump(Channel *c, int late) {
    volatile PlatVoice *v = &voices[c->voice];
    int16_t *ring = rings[c->voice];
    if (c->started && v->seen_start == v->start) {
        uint32_t position = v->position;
        c->played += (position - c->last) & (RING - 1);
        c->last = position;
        if (late || (int32_t)(c->played - c->written) > 0) {
            if (c->ended) { end(c); return; }
            c->written = c->played;
        }
    }
    uint32_t until = c->played + RING - MARGIN;
    while ((int32_t)(until - c->written) > 0 && !c->ended) {
        uint32_t at = c->written & (RING - 1), room = until - c->written;
        if (room > RING - at) room = RING - at;
        int made = make(c, ring + at, (int)room);
        c->written += (uint32_t)made;
        if ((uint32_t)made < room && !c->ended) break;
    }
    // Never the old samples again. What is silent already stays so.
    uint32_t from = (int32_t)(c->quiet - c->written) > 0 ? c->quiet : c->written;
    for (uint32_t i = from; (int32_t)(until - i) > 0; ++i) ring[i & (RING - 1)] = 0;
    c->quiet = until;
    if (c->started && c->ended && (int32_t)(c->played - c->written) >= 0 && v->seen_start == v->start) end(c);
}

static void set_voice(const Channel *c) {
    volatile PlatVoice *v = &voices[c->voice];
    uint32_t rate = c->id < 0x10000 ? sound_at(c->id)->rate : RATE;
    v->rate = (float)rate * (float)c->pitch * (1.0f / (100 * 48000.0f));
    v->left = c->left;
    v->right = c->right;
}

// ---- Music, written by tools/hlconv/musicconv.py: blocks of 1,024 bytes with 1,017 samples of each side, IMA ADPCM as in
// WAV files. Seven are read at a time, into a ring that lasts almost a second and a half.

enum { M_BLOCK = 1024, M_SAMPLES = 1017, M_BLOCKS = 7, M_RING = 32768, M_RATE = 22050 };
static struct { int track, again, on; uint32_t bytes, at, written, played, last; char path[32]; } music;
static int16_t music_ring[M_RING][2];
static uint8_t music_blocks[M_BLOCK * M_BLOCKS] __attribute__((aligned(4)));


static void music_stop(void) {
    if (!music.on) return;
    ++voices[VOICES].stop;
    music.on = 0;
    // What is in the ring but was not heard is read again.
    uint32_t ahead = (music.written - music.played) / M_SAMPLES * M_BLOCK;
    music.at = music.at > ahead ? music.at - ahead : 0;
    music.written = music.played;
}

void music_play(int track, int again) {
    if (ready <= 0) return;
    music_stop();
    memset(&music, 0, sizeof music);
    if (track < 1 || track > 28) return;
    strcpy(music.path, "/hl/music/00.adp");
    music.path[10] = (char)('0' + track / 10);
    music.path[11] = (char)('0' + track % 10);
    if (plat_file_size(music.path, &music.bytes) || music.bytes < M_BLOCK) return;
    music.track = track;
    music.again = again;
}

HL_HOT static void music_unpack(const uint8_t *b) {
    int value[2], index[2];
    for (int k = 0; k < 2; ++k) {
        value[k] = *(const int16_t *)(b + k * 4);
        index[k] = b[k * 4 + 2] > 88 ? 88 : b[k * 4 + 2];
        music_ring[music.written & (M_RING - 1)][k] = (int16_t)value[k];
    }
    for (uint32_t i = 0; i < M_SAMPLES - 1; ++i) {      // 8 samples of one side, then 8 of the other
        int16_t *to = music_ring[(music.written + 1 + i) & (M_RING - 1)];
        for (int k = 0; k < 2; ++k) {
            const uint8_t *group = b + 8 + (i >> 3) * 8 + k * 4;
            to[k] = (int16_t)unpack(group - 4, i & 7, &value[k], &index[k]);       // unpack skips a block's head
        }
    }
    music.written += M_SAMPLES;
}

static void music_update(void) {
    volatile PlatVoice *v = &voices[VOICES];
    if (!music.track) return;
    if (music.on && v->seen_start == v->start) {
        uint32_t position = v->position;
        music.played += (position - music.last) & (M_RING - 1);
        music.last = position;
        if ((int32_t)(music.played - music.written) > 0) music.written = music.played;     // too late: go on from here
    }
    uint32_t held = music.written - music.played;
    if (music.at >= music.bytes / M_BLOCK * M_BLOCK) {
        if (music.again) music.at = 0;
        else if (!held || !music.on) { music_play(0, 0); return; }
    }
    // Speech reads its piece first, unless the music is about to run out.
    if (music.at < music.bytes && held + M_SAMPLES * M_BLOCKS + 64 <= M_RING && (reads_left > 0 || held < M_RING / 4)) {
        uint32_t bytes = music.bytes - music.at < sizeof music_blocks ? (music.bytes - music.at) / M_BLOCK * M_BLOCK : sizeof music_blocks;
        if (plat_file_read(music.path, music_blocks, music.at, bytes)) { music_play(0, 0); return; }
        ++sound_stats.reads;
        for (uint32_t i = 0; i < bytes; i += M_BLOCK) music_unpack(music_blocks + i);
        music.at += bytes;
    }
    if (music.at >= music.bytes / M_BLOCK * M_BLOCK && !music.again)    // the end: silence after it
        for (uint32_t i = music.written; i - music.played < M_RING - 64; ++i) *(uint32_t *)music_ring[i & (M_RING - 1)] = 0;
    v->left = v->right = 0.45f * music_volume;
    if (!music.on && music.written != music.played && v->seen_stop == v->stop && v->state != 1) {
        v->samples = (uint32_t)(uintptr_t)music_ring;
        v->frames = v->loop_end = M_RING;
        v->channels = 2;
        v->loop_start = 0;
        v->start_frame = music.played & (M_RING - 1);
        v->rate = (float)M_RATE * (1 / 48000.0f);
        music.last = music.played & (M_RING - 1);
        ++v->start;
        music.on = 1;
    }
}

void sound_update(const float eye[3], const float right[3], int listener, int (*where)(int, float[3])) {
    uint32_t start = plat_micros(), shortest = (RING - MARGIN) * 90u;      // microseconds a full ring lasts, 11 kHz at normal pitch
    if (ready <= 0) return;
    int late = start - before_us > shortest / 2;    // twice the pitch empties it in half the time
    before_us = start;
    ++now;
    reads_left = READS;
    sound_stats.playing = sound_stats.waiting = 0;
    sound_stats.reads = 0;
    for (Channel *c = channels; c < channels + CHANNELS; ++c) {
        if (!c->used) continue;
        if (!c->placed) where(c->entity, c->place);         // the last place if it is gone
        hear(c, eye, right, listener);
        if (c->voice < 0) {
            if (loudness(c) < 0.004f) { if (!loops(c)) end(c); continue; }
            int v = find_voice(c);
            if (v < 0) continue;
            rewind_channel(c);
            c->voice = (int16_t)v;
            taken[v] = 1;
            c->written = c->played = c->last = 0;
            c->started = 0;
            pump(c, 0);
            if (!c->written) {                  // its first piece is not here yet: try again
                if (c->ended) end(c);
                else { taken[v] = 0; c->voice = -1; }
                continue;
            }
            volatile PlatVoice *p = &voices[v];
            p->samples = (uint32_t)(uintptr_t)rings[v];
            p->frames = p->loop_end = RING;
            p->channels = 1;
            p->loop_start = p->start_frame = 0;
            set_voice(c);
            ++p->start;
            c->started = 1;
        } else if (loops(c) && loudness(c) < 0.002f) { leave_voice(c); continue; }
        else {
            pump(c, late);
            if (!c->used) continue;
            set_voice(c);
        }
        ++sound_stats.playing;
    }
    music_update();
    sound_stats.us = plat_micros() - start;
}

int sound_mouth(int entity) {
    for (const Channel *c = channels; c < channels + CHANNELS; ++c) {
        if (!c->used || c->voice < 0 || c->entity != entity || (c->kind != SOUND_VOICE && c->kind != SOUND_STREAM)) continue;
        int sum = 0;
        for (uint32_t i = 0; i < 128; ++i) sum += abs(rings[c->voice][(c->played + i * 4) & (RING - 1)]) >> 8;
        return sum >> 7 > 64 ? 64 : sum >> 7;
    }
    return 0;
}
