#include "sound.h"
#include "mem.h"
#include "plat.h"

// A ring's voice plays once, up to the last frame written, and is told of more while it plays. If nobody writes for too long
// it ends by itself: then there is silence and never an old sound again. Instead of starting over at the ring's end, what is
// left moves to its beginning and the voice's address moves with it, so that the numbers of its frames go on.
typedef struct {
    int8_t source;                          // -1: free, or its last source has nothing to do with it any more
    bool stopping, moved;                   // moved: until the mixer has seen it, what was there before must not change
    uint32_t moved_at;
    uint32_t base, written;                 // the first frame in the ring, and the one after the last, by the voice's numbers
    uint64_t begin;                         // where the voice's frame 0 is in the sound
} Ring;
Source sources[SOURCES];
static Ring rings[RINGS];
static SoundDevice device;
static bool running, busy;
static uint64_t now, fed;
enum { FEED_NANOS = 2500000 };

// ---- buffers and queues, in the VM's memory. Their numbers start at 1 ----

static struct { Ref at; uint32_t made, free; } buffers, nodes;
typedef struct { uint32_t buffer, next; } Node;
static Ref buffer_at(uint32_t n) { return buffers.at + (n - 1) * (uint32_t)sizeof(SoundBuffer); }
static Ref node_at(uint32_t n) { return nodes.at + (n - 1) * (uint32_t)sizeof(Node); }
static Node node_get(uint32_t n) { Node v; mem_read(node_at(n), &v, sizeof v); return v; }
static SoundBuffer buffer_get(uint32_t n) { SoundBuffer b; mem_read(buffer_at(n), &b, sizeof b); return b; }
static void buffer_put(uint32_t n, const SoundBuffer *b) { mem_write(buffer_at(n), b, sizeof *b); }

uint32_t sound_buffer_new(void) {
    uint32_t n = buffers.free;
    if (n) buffers.free = buffer_get(n).next;
    else if (buffers.made == SOUND_BUFFERS) return 0;
    else n = ++buffers.made;
    buffer_put(n, &(SoundBuffer){.used = 1});
    return n;
}
bool sound_buffer(uint32_t number, SoundBuffer *b) {
    if (!number || number > buffers.made) return false;
    *b = buffer_get(number);
    return b->used;
}
void sound_buffer_free(uint32_t number) {
    SoundBuffer b = buffer_get(number);
    if (b.data) native_free(b.data);
    buffer_put(number, &(SoundBuffer){.next = buffers.free});
    buffers.free = number;
}
bool sound_buffer_fill(uint32_t number, Ref from, uint32_t bytes, uint32_t channels, uint32_t sample_bytes, uint32_t hz) {
    SoundBuffer b = buffer_get(number);
    Ref data = bytes ? native_alloc(bytes) : 0;
    if (bytes && !data) return false;
    if (b.data) native_free(b.data);
    if (bytes) mem_copy(data, from, bytes);
    b.data = data; b.frames = bytes / (channels * sample_bytes); b.hz = hz; b.channels = (uint8_t)channels; b.bytes = (uint8_t)sample_bytes;
    buffer_put(number, &b);
    return true;
}

bool sound_queue(Source *s, uint32_t buffer) {
    uint32_t n = nodes.free;
    if (n) nodes.free = node_get(n).next;
    else if (nodes.made == SOUND_NODES) return false;
    else n = ++nodes.made;
    mem_write(node_at(n), &(Node){buffer, 0}, sizeof(Node));
    if (s->last) mem_w32(node_at(s->last) + 4, n);
    else s->first = n;
    s->last = n;
    ++s->queued;
    mem_w32(buffer_at(buffer) + offsetof(SoundBuffer, users), buffer_get(buffer).users + 1);
    return true;
}
Ref sound_node(uint32_t node) { return node_at(node); }
uint32_t sound_unqueue(Source *s) {
    uint32_t n = s->first;
    Node v = node_get(n);
    s->first = v.next;
    if (!v.next) s->last = 0;
    --s->queued;
    if (s->processed) --s->processed;
    if (s->node == n) s->node = 0;          // only while it is not playing
    if (s->next == n) s->next = 0;
    mem_w32(node_at(n) + 4, nodes.free);
    nodes.free = n;
    mem_w32(buffer_at(v.buffer) + offsetof(SoundBuffer, users), buffer_get(v.buffer).users - 1);
    return v.buffer;
}

// ---- where a source is ----

static uint32_t frames_of(uint32_t node) { return buffer_get(node_get(node).buffer).frames; }
static uint32_t after(const Source *s, uint32_t node) { uint32_t n = node_get(node).next; return n || !s->loop ? n : s->first; }
static float rate_of(const Source *s) { float r = s->pitch * (float)s->hz / SOUND_HZ; return r < 8 ? r : 8; }
static float loudness(const Source *s) { return s->left > s->right ? s->left : s->right; }

// The mixer writes state after everything else, so what it has not looked at since enter() is idle at frame 0.
static bool silent(const volatile Voice *v) { return v->seen_stop == v->stop && v->state != VOICE_PLAYING; }
static void leave(Source *s, bool come_back) {      // its voice fades out within 2.67 ms. come_back: go on where it stopped
    if (s->ring < 0) return;
    Ring *r = &rings[s->ring];
    volatile Voice *v = &device.voices[s->ring];
    if (!r->stopping) { r->stopping = true; v->stop = v->stop + 1; }
    s->leaving = come_back;
    if (!come_back) { r->source = -1; s->ring = -1; }
}
static void end(Source *s) { s->state = SOURCE_STOPPED; s->processed = s->queued; leave(s, false); }
static void advance(Source *s, uint64_t to) {
    while (to >= s->begin + s->length) {
        uint32_t next = after(s, s->node);
        if (!next) { s->played = s->begin + s->length; end(s); return; }
        s->processed = next == s->first ? 0 : s->processed + 1;
        s->begin += s->length;
        if (next == s->node) {
            if (!s->length) { end(s); return; }
            s->begin += (to - s->begin) / s->length * s->length;
        } else if (next == s->first && s->begin == 0) { end(s); return; }       // a loop without a single frame
        s->node = next;
        s->length = frames_of(next);
    }
    s->played = to;
}
static uint64_t by_clock(Source *s) {       // what has been played since the last look, if nothing held it up
    uint64_t micros = (now - s->looked) / 1000, parts = micros * (uint64_t)(rate_of(s) * SOUND_HZ + 0.5f) + s->rest;
    s->looked += micros * 1000;
    s->rest = (uint32_t)(parts % 1000000);
    return s->played + parts / 1000000;
}
static void look(Source *s) {
    if (s->ring < 0) { if (s->state == SOURCE_PLAYING) advance(s, by_clock(s)); return; }
    Ring *r = &rings[s->ring];
    volatile Voice *v = &device.voices[s->ring];
    if (s->leaving) {
        if (!silent(v)) return;
        uint64_t to = r->begin + v->position;
        r->source = -1; r->stopping = false;
        s->ring = -1; s->leaving = false;
        s->looked = now;
        s->rest = 0;
        if (to < s->played) to = s->played;
        if (s->state != SOURCE_STOPPED) advance(s, to);
        return;
    }
    if (v->state == VOICE_IDLE) { s->looked = now; return; }
    if (v->state != VOICE_PLAYING) {        // it is the end, or nobody came for too long. What was added after that was not heard
        uint64_t heard = r->begin + v->position + 1, to = by_clock(s);
        r->source = -1;
        s->ring = -1;
        advance(s, heard);
        if (s->state == SOURCE_PLAYING && to > heard) advance(s, to);
        return;
    }
    s->looked = now;
    s->rest = 0;
    uint64_t to = r->begin + v->position;
    if (to > s->played) advance(s, to);
}
void sound_look(Source *s) { if (running) { now = plat_sound_time(); look(s); } }

uint32_t sound_processed(const Source *s) { return s->loop ? 0 : s->processed; }
uint32_t sound_offset(const Source *s) {
    if (s->state != SOURCE_PLAYING && s->state != SOURCE_PAUSED) return 0;
    uint64_t frames = s->played - s->begin;
    for (uint32_t n = s->first; n && n != s->node; n = node_get(n).next) frames += frames_of(n);
    return (uint32_t)frames;
}
void sound_loop(Source *s, bool on) {
    sound_look(s);
    if (s->loop && !on && s->stream && !s->leaving) leave(s, true);     // its ring may hold the next round already
    s->loop = on;
}

// ---- rings ----

static uint32_t next_frames(Source *s, uint8_t *to, uint32_t count) {       // 16 bits each. Fewer: the queue has no more now
    uint32_t done = 0, sides = s->channels, idle = 0;
    while (done < count) {
        SoundBuffer b = buffer_get(node_get(s->next).buffer);
        uint32_t n = b.frames - s->next_at;
        if (!n) {
            uint32_t next = after(s, s->next);
            if (!next || ++idle > s->queued) break;
            s->next = next;
            s->next_at = 0;
            continue;
        }
        idle = 0;
        if (n > count - done) n = count - done;
        uint32_t values = n * sides;
        uint8_t *at = to + done * sides * 2;
        if (s->bytes == 2) mem_read(b.data + s->next_at * sides * 2, at, values * 2);
        else {
            mem_read(b.data + s->next_at * sides, at + values, values);
            for (uint32_t i = 0; i < values; ++i) ((int16_t *)at)[i] = (int16_t)((at[values + i] - 128) * 256);
        }
        done += n;
        s->next_at += n;
    }
    return done;
}
static void fill(uint32_t number) {
    Ring *r = &rings[number];
    Source *s = &sources[r->source];
    volatile Voice *v = &device.voices[number];
    uint8_t *memory = device.rings + number * RING_BYTES;
    uint32_t size = s->channels * 2u, room = RING_BYTES / size, position = v->position;
    v->left = s->left;
    v->right = s->right;
    v->rate = rate_of(s);
    if (r->moved) {
        if (position == r->moved_at) return;
        r->moved = false;
    }
    uint32_t used = r->written - r->base, n = next_frames(s, memory + used * size, room - used);
    if (n) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        v->frames = r->written += n;
        used += n;
    }
    uint32_t gone = position - r->base, left = used - gone;
    if (gone < left || room - used >= gone) return;
    if ((r->base + gone) * size > device.before) { leave(s, true); return; }        // after more than half a minute: its numbers start at 0 again
    memcpy(memory, memory + gone * size, left * size);
    r->base += gone;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    v->samples = device.at + number * RING_BYTES - r->base * size;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    r->moved_at = v->position;              // the mixer reads the address before it plays 128 frames, and writes the position after them
    r->moved = true;
}
static void enter(Source *s, uint32_t number) {
    volatile Voice *v = &device.voices[number];
    Ring *r = &rings[number];
    *r = (Ring){.source = (int8_t)(s - sources), .begin = s->played};
    s->next = s->node;
    s->next_at = (uint32_t)(s->played - s->begin);
    r->written = next_frames(s, device.rings + number * RING_BYTES, RING_BYTES / (s->channels * 2u));
    if (!r->written) { r->source = -1; return; }
    s->ring = (int8_t)number;
    s->looked = now;
    v->samples = device.at + number * RING_BYTES;
    v->frames = r->written;
    v->channels = s->channels;
    v->loop_start = v->loop_end = v->start_frame = 0;
    v->position = 0;                        // it is silent, so the mixer does not write to it
    v->state = VOICE_IDLE;
    v->rate = rate_of(s);
    v->left = s->left;
    v->right = s->right;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    v->start = v->start + 1;
}
static void share_rings(void) {             // the loudest get them
    uint32_t coming = 0;                    // rings that will be free soon
    for (uint32_t i = 0; i < RINGS; ++i) {
        volatile Voice *v = &device.voices[i];
        Ring *r = &rings[i];
        if (r->stopping && r->source < 0 && silent(v)) r->stopping = false;
        coming += r->stopping;
    }
    bool seen[SOURCES] = {false};
    for (;;) {
        Source *best = NULL, *least = NULL;
        for (Source *s = sources; s < sources + SOURCES; ++s)
            if (s->state == SOURCE_PLAYING && s->ring < 0 && !seen[s - sources] && loudness(s) > 0 && (!best || loudness(s) > loudness(best))) best = s;
        if (!best) return;
        seen[best - sources] = true;
        uint32_t i = 0;
        while (i < RINGS && (rings[i].source >= 0 || rings[i].stopping)) ++i;
        if (i < RINGS) { enter(best, i); continue; }
        if (coming) { --coming; continue; }
        for (Source *s = sources; s < sources + SOURCES; ++s) if (s->ring >= 0 && !s->leaving && (!least || loudness(s) < loudness(least))) least = s;
        if (!least || loudness(best) <= loudness(least) * 1.25f) return;
        leave(least, true);
    }
}
static void feed(void) {
    fed = now;
    busy = false;
    for (Source *s = sources; s < sources + SOURCES; ++s) if (s->state > SOURCE_INITIAL) { look(s); busy |= s->state == SOURCE_PLAYING || s->leaving; }
    share_rings();
    for (uint32_t i = 0; i < RINGS; ++i) { if (rings[i].source >= 0 && !rings[i].stopping) fill(i); busy |= rings[i].stopping; }
}
bool sound_busy(void) { return busy; }
void sound_feed(void) {
    if (!busy) return;
    now = plat_sound_time();
    if (now - fed >= FEED_NANOS) feed();
}

// ---- what programs do ----

bool sound_start(void) {
    if (running) return true;
    if (device.voices) memset((void *)device.voices, 0, RINGS * sizeof(Voice));     // what was played before must not be heard again
    if (!plat_sound_open(&device)) return false;
    for (uint32_t i = 0; i < SOURCES; ++i) sources[i] = (Source){.ring = -1};
    for (uint32_t i = 0; i < RINGS; ++i) rings[i] = (Ring){.source = -1};
    if (!buffers.at) { buffers.at = native_alloc(SOUND_BUFFERS * sizeof(SoundBuffer)); nodes.at = native_alloc(SOUND_NODES * sizeof(Node)); }
    buffers.made = buffers.free = nodes.made = nodes.free = 0;
    return running = true;
}
void sound_stop(void) {
    if (!running) return;
    plat_sound_close();
    running = busy = false;
    for (uint32_t n = 1; n <= buffers.made; ++n) { SoundBuffer b = buffer_get(n); if (b.data) native_free(b.data); }
}
bool sound_running(void) { return running; }

Source *sound_source_new(void) {
    for (Source *s = sources; s < sources + SOURCES; ++s) if (!s->state) { *s = (Source){.state = SOURCE_INITIAL, .ring = -1, .pitch = 1, .left = 1, .right = 1}; return s; }
    return NULL;
}
void sound_source_free(Source *s) {
    leave(s, false);
    sound_detach(s);
    s->state = SOURCE_FREE;
}
void sound_detach(Source *s) { while (s->first) sound_unqueue(s); s->stream = false; s->processed = 0; }
static bool restart(Source *s) {            // at the beginning. False: there is nothing to play
    leave(s, false);
    s->processed = 0;
    s->begin = s->played = 0;
    s->rest = 0;
    s->node = s->first;
    s->length = s->first ? frames_of(s->first) : 0;
    for (uint32_t n = s->first; n; n = node_get(n).next) {
        SoundBuffer b = buffer_get(node_get(n).buffer);
        if (b.frames) { s->channels = b.channels; s->bytes = b.bytes; s->hz = b.hz; return true; }
    }
    return false;
}
void sound_play(Source *s) {
    now = plat_sound_time();
    look(s);
    if (s->state != SOURCE_PAUSED && !restart(s)) { end(s); return; }
    s->state = SOURCE_PLAYING;
    s->looked = now;
    if (!s->leaving) advance(s, s->played);         // past empty buffers
    feed();
}
void sound_halt(Source *s) { if (s->state != SOURCE_INITIAL) end(s); }
void sound_pause(Source *s) {
    if (s->state != SOURCE_PLAYING) return;
    now = plat_sound_time();
    look(s);
    if (s->state != SOURCE_PLAYING) return;
    s->state = SOURCE_PAUSED;
    leave(s, true);
    busy = true;
}
void sound_rewind(Source *s) { leave(s, false); s->processed = 0; s->state = SOURCE_INITIAL; }
