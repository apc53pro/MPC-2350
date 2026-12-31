// The C part of overlay/org/lwjgl/openal: OpenAL 1.1 without its Doppler effect, cones, recording and other distance formulas.
#include "native.h"
#include "plat.h"
#include "sound.h"
#include "start.h"

enum { BAD_NAME = 0xa001, BAD_ENUM, BAD_VALUE, BAD_OPERATION, NO_MEMORY };
enum { RELATIVE = 0x202, INNER_ANGLE = 0x1001, OUTER_ANGLE, PITCH, POSITION, DIRECTION, VELOCITY, LOOPING, BUFFER = 0x1009, GAIN, MIN_GAIN = 0x100d, MAX_GAIN, ORIENTATION, STATE,
    QUEUED = 0x1015, PROCESSED, REFERENCE = 0x1020, ROLLOFF, OUTER_GAIN, MAX_DISTANCE, SECONDS, SAMPLES, BYTES, TYPE };
typedef struct { float gain, least, most, reference, rolloff, farthest, at[3]; bool relative; } Place;
static Place places[SOURCES];
static struct { float gain, at[3], ahead[3], up[3]; } listener;
static uint32_t error;
static bool told;

static void fail(uint32_t code) { if (!error) error = code; }
static float f(uint32_t word) { union { uint32_t i; float f; } u = {word}; return u.f; }
static uint32_t w(float value) { union { float f; uint32_t i; } u = {value}; return u.i; }
static void missing(void) {
    static const char text[] = "OpenAL: the Doppler effect and directed sounds are left out\n";
    if (!told) plat_out(2, text, sizeof text - 1);
    told = true;
}
static Source *source_of(uint32_t name) {
    if (name && name <= SOURCES && sources[name - 1].state) return &sources[name - 1];
    fail(BAD_NAME);
    return NULL;
}
static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float limited(float v, float least, float most) { return v > most ? most : v < least ? least : v; }

static void set_level(Source *s) {
    const Place *p = &places[s - sources];
    SoundBuffer b;
    float gain = p->gain, side = 0;
    bool two = s->first && sound_buffer(mem_r32(sound_node(s->first)), &b) && b.channels == 2;
    if (!two) {                             // sounds with two sides have no place
        float to[3], across[3], *a = listener.ahead, *u = listener.up;
        for (int i = 0; i < 3; ++i) to[i] = p->at[i] - (p->relative ? 0 : listener.at[i]);
        float far = __builtin_sqrtf(dot(to, to)), d = limited(far, p->reference, p->farthest), under = p->reference + p->rolloff * (d - p->reference);
        if (p->reference > 0 && under > 0) gain *= p->reference / under;
        for (int i = 0; i < 3; ++i) across[i] = a[(i + 1) % 3] * u[(i + 2) % 3] - a[(i + 2) % 3] * u[(i + 1) % 3];
        float wide = __builtin_sqrtf(dot(across, across));
        if (far > 0 && wide > 0) side = limited(p->relative ? to[0] / far : dot(to, across) / (far * wide), -1, 1);
    }
    gain = limited(gain, p->least, p->most) * listener.gain;
    s->left = two ? gain : gain * __builtin_sqrtf((1 - side) / 2);
    s->right = two ? gain : gain * __builtin_sqrtf((1 + side) / 2);
}
static void set_levels(void) { for (Source *s = sources; s < sources + SOURCES; ++s) if (s->state) set_level(s); }

static NativeResult closed(NativeCall *c) { return vm_throw(c->thread, "java/lang/IllegalStateException", "OpenAL is not open"); }
#define DO(name, ...) static NativeResult name(NativeCall *c) { const uint32_t *a = c->args; (void)a; if (!sound_running()) return closed(c); __VA_ARGS__; return NAT_DONE; }

static NativeResult open(NativeCall *c) {
    error = 0;
    memset(&listener, 0, sizeof listener);
    listener.gain = 1; listener.ahead[2] = -1; listener.up[1] = 1;
    return return_int(c, sound_start());
}
static NativeResult close(NativeCall *c) { (void)c; sound_stop(); return NAT_DONE; }
static NativeResult is_open(NativeCall *c) { return return_int(c, sound_running()); }
DO(get_error, uint32_t e = error; error = 0; return return_int(c, e))

// ---- buffers ----

DO(new_buffer, uint32_t n = sound_buffer_new(); if (!n) fail(NO_MEMORY); return return_int(c, n))
DO(is_buffer, SoundBuffer b; return return_int(c, sound_buffer(a[0], &b)))
DO(delete_buffers,                                  // (place, count): all or none
    for (int go = 0; go < 2; ++go) for (uint32_t i = 0; i < a[1]; ++i) {
        SoundBuffer b;
        uint32_t n = mem_r32(a[0] + 4 * i);
        if (!n) continue;
        bool there = sound_buffer(n, &b);
        if (go) { if (there) sound_buffer_free(n); }
        else if (!there || b.users) { fail(there ? BAD_OPERATION : BAD_NAME); return NAT_DONE; }
    })
DO(data,                                            // (buffer, format, place, bytes, hz)
    SoundBuffer b;
    uint32_t shape = a[1] - 0x1100;
    if (!sound_buffer(a[0], &b)) fail(BAD_NAME);
    else if (shape > 3) fail(BAD_ENUM);
    else {
        uint32_t channels = 1 + (shape >> 1);
        uint32_t bytes = 1 + (shape & 1);
        if (b.users) fail(BAD_OPERATION);
        else if (a[3] % (channels * bytes) || !a[4] || a[4] > 1000000) fail(BAD_VALUE);
        else if (!sound_buffer_fill(a[0], a[2], a[3], channels, bytes, a[4])) fail(NO_MEMORY);
    })
DO(get_buffer,                                      // (buffer, name)
    SoundBuffer b;
    if (!sound_buffer(a[0], &b)) { fail(BAD_NAME); return return_int(c, 0); }
    switch (a[1]) {
    case 0x2001: return return_int(c, b.hz);
    case 0x2002: return return_int(c, b.bytes * 8u);
    case 0x2003: return return_int(c, b.channels);
    case 0x2004: return return_int(c, b.frames * b.channels * b.bytes);
    default: fail(BAD_ENUM); return return_int(c, 0);
    })

// ---- sources ----

DO(new_source,
    Source *s = sound_source_new();
    if (!s) { fail(NO_MEMORY); return return_int(c, 0); }
    places[s - sources] = (Place){.gain = 1, .most = 1, .reference = 1, .rolloff = 1, .farthest = 3.402823466e38f};
    set_level(s);
    return return_int(c, (uint32_t)(s - sources) + 1))
DO(is_source, return return_int(c, a[0] && a[0] <= SOURCES && sources[a[0] - 1].state))
DO(delete_sources,
    for (uint32_t i = 0; i < a[1]; ++i) if (!source_of(mem_r32(a[0] + 4 * i))) return NAT_DONE;
    for (uint32_t i = 0; i < a[1]; ++i) { uint32_t n = mem_r32(a[0] + 4 * i); if (sources[n - 1].state) sound_source_free(&sources[n - 1]); })
DO(command,                                         // (source, what)
    Source *s = source_of(a[0]);
    if (s) { if (a[1] == 0) { set_level(s); sound_play(s); } else if (a[1] == 1) sound_halt(s); else if (a[1] == 2) sound_pause(s); else sound_rewind(s); })
DO(queue,                                           // (source, place, count): all or none
    Source *s = source_of(a[0]);
    SoundBuffer b;
    SoundBuffer like = {0};
    if (!s) return NAT_DONE;
    if (s->first && !s->stream) { fail(BAD_OPERATION); return NAT_DONE; }
    if (s->first) sound_buffer(mem_r32(sound_node(s->first)), &like);
    for (uint32_t i = 0; i < a[2]; ++i) {
        if (!sound_buffer(mem_r32(a[1] + 4 * i), &b)) { fail(BAD_NAME); return NAT_DONE; }
        if (!like.hz) like = b;
        else if (b.hz && (b.hz != like.hz || b.channels != like.channels || b.bytes != like.bytes)) { fail(BAD_OPERATION); return NAT_DONE; }
    }
    for (uint32_t i = 0; i < a[2]; ++i) if (!sound_queue(s, mem_r32(a[1] + 4 * i))) { fail(NO_MEMORY); return NAT_DONE; }
    if (a[2]) s->stream = true;
    set_level(s))
DO(unqueue,                                         // (source, place, count)
    Source *s = source_of(a[0]);
    if (!s) return NAT_DONE;
    sound_look(s);
    if ((int32_t)a[2] < 0 || a[2] > (s->stream ? sound_processed(s) : 0)) fail(BAD_VALUE);
    else for (uint32_t i = 0; i < a[2]; ++i) mem_w32(a[1] + 4 * i, sound_unqueue(s)))
DO(set_float,                                       // (source, name, value)
    Source *s = source_of(a[0]);
    float v = f(a[2]);
    if (!s) return NAT_DONE;
    Place *p = &places[s - sources];
    float *to = NULL;
    float most = 3.402823466e38f;
    switch (a[1]) {
    case PITCH: if (v > 0 && v <= most) { sound_look(s); s->pitch = v; } else fail(BAD_VALUE); return NAT_DONE;
    case GAIN: to = &p->gain; break;
    case MIN_GAIN: to = &p->least; most = 1; break;
    case MAX_GAIN: to = &p->most; most = 1; break;
    case REFERENCE: to = &p->reference; break;
    case ROLLOFF: to = &p->rolloff; break;
    case MAX_DISTANCE: to = &p->farthest; break;
    case INNER_ANGLE: case OUTER_ANGLE: if (v != 360) missing(); return NAT_DONE;
    case OUTER_GAIN: return NAT_DONE;
    default: fail(BAD_ENUM); return NAT_DONE;
    }
    if (!(v >= 0 && v <= most)) { fail(BAD_VALUE); return NAT_DONE; }
    *to = v;
    set_level(s))
DO(set_three,                                       // (source, name, x, y, z)
    Source *s = source_of(a[0]);
    if (!s) return NAT_DONE;
    if (a[1] == POSITION) {
        for (int i = 0; i < 3; ++i) if (!__builtin_isfinite(f(a[2 + i]))) { fail(BAD_VALUE); return NAT_DONE; }
        for (int i = 0; i < 3; ++i) places[s - sources].at[i] = f(a[2 + i]);
        set_level(s);
    } else if (a[1] != DIRECTION && a[1] != VELOCITY) fail(BAD_ENUM);
    else if (f(a[2]) != 0 || f(a[3]) != 0 || f(a[4]) != 0) missing())
DO(set_int,                                         // (source, name, value)
    Source *s = source_of(a[0]);
    SoundBuffer b;
    if (!s) return NAT_DONE;
    if (a[1] == RELATIVE || a[1] == LOOPING) {
        if (a[2] > 1) fail(BAD_VALUE);
        else if (a[1] == LOOPING) sound_loop(s, a[2]);
        else { places[s - sources].relative = a[2]; set_level(s); }
    } else if (a[1] == BUFFER) {
        sound_look(s);
        if (a[2] && !sound_buffer(a[2], &b)) fail(BAD_VALUE);
        else if (s->state == SOURCE_PLAYING || s->state == SOURCE_PAUSED) fail(BAD_OPERATION);
        else {
            sound_detach(s);
            if (a[2] && !sound_queue(s, a[2])) fail(NO_MEMORY);
            set_level(s);
        }
    } else fail(BAD_ENUM))
DO(get_int,                                         // (source, name)
    Source *s = source_of(a[0]);
    if (!s) return return_int(c, 0);
    sound_look(s);
    switch (a[1]) {
    case STATE: return return_int(c, 0x1010u + s->state);
    case QUEUED: return return_int(c, s->queued);
    case PROCESSED: return return_int(c, s->stream ? sound_processed(s) : 0);
    case BUFFER: { uint32_t node = s->stream && s->node ? s->node : s->first; return return_int(c, node ? mem_r32(sound_node(node)) : 0); }
    case LOOPING: return return_int(c, s->loop);
    case RELATIVE: return return_int(c, places[s - sources].relative);
    case TYPE: return return_int(c, s->stream ? 0x1029 : s->first ? 0x1028 : 0x1030);
    case SAMPLES: return return_int(c, sound_offset(s));
    case BYTES: return return_int(c, sound_offset(s) * s->channels * s->bytes);
    default: fail(BAD_ENUM); return return_int(c, 0);
    })
DO(get_float,
    Source *s = source_of(a[0]);
    if (!s) return return_int(c, 0);
    const Place *p = &places[s - sources];
    float v = 0;
    switch (a[1]) {
    case PITCH: v = s->pitch; break;
    case GAIN: v = p->gain; break;
    case MIN_GAIN: v = p->least; break;
    case MAX_GAIN: v = p->most; break;
    case REFERENCE: v = p->reference; break;
    case ROLLOFF: v = p->rolloff; break;
    case MAX_DISTANCE: v = p->farthest; break;
    case INNER_ANGLE: case OUTER_ANGLE: v = 360; break;
    case OUTER_GAIN: break;
    case SECONDS: sound_look(s); if (s->hz) v = (float)sound_offset(s) / (float)s->hz; break;
    default: fail(BAD_ENUM);
    }
    return return_int(c, w(v)))

// ---- the listener ----

DO(listen,                                          // (name, six numbers)
    float v[6];
    for (int i = 0; i < 6; ++i) if (!__builtin_isfinite(v[i] = f(a[1 + i]))) { fail(BAD_VALUE); return NAT_DONE; }
    switch (a[0]) {
    case GAIN: if (v[0] < 0) fail(BAD_VALUE); else listener.gain = v[0]; break;
    case POSITION: memcpy(listener.at, v, 12); break;
    case ORIENTATION: memcpy(listener.ahead, v, 12); memcpy(listener.up, v + 3, 12); break;
    case VELOCITY: if (v[0] != 0 || v[1] != 0 || v[2] != 0) missing(); return NAT_DONE;
    default: fail(BAD_ENUM); return NAT_DONE;
    }
    set_levels())

#define A "org/lwjgl/openal/AL"
#define B "org/lwjgl/openal/AL10"
static const NativeEntry table[] = {
    {A, "open", NULL, open}, {A, "close", NULL, close}, {A, "isCreated", NULL, is_open}, {B, "alGetError", NULL, get_error},
    {B, "alGenBuffers", "()I", new_buffer}, {B, "alIsBuffer", NULL, is_buffer}, {B, "deleteBuffers", NULL, delete_buffers}, {B, "data", NULL, data}, {B, "alGetBufferi", NULL, get_buffer},
    {B, "alGenSources", "()I", new_source}, {B, "alIsSource", NULL, is_source}, {B, "deleteSources", NULL, delete_sources}, {B, "command", NULL, command}, {B, "queue", NULL, queue}, {B, "unqueue", NULL, unqueue},
    {B, "alSourcef", NULL, set_float}, {B, "alSource3f", NULL, set_three}, {B, "alSourcei", NULL, set_int}, {B, "alGetSourcei", NULL, get_int}, {B, "alGetSourcef", NULL, get_float}, {B, "listen", NULL, listen},
};
void native_al_start(void) { native_table(table, sizeof table / sizeof *table); }
