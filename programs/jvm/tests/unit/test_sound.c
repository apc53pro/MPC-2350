// The rings of sound.c, played by the firmware's mixer.
#include "check.h"
#define plat_sound_open test_open
#define plat_sound_close test_close
#define plat_sound_time test_time
bool test_open(SoundDevice *);
void test_close(void);
uint64_t test_time(void);
#include "../../src/sound.h"
#include "../../src/mem.h"
#include "../../src/plat.h"
static void slow_read(Ref, void *, uint32_t);
static uint32_t reading;                    // blocks that are heard while a piece of a sound comes from the card
#define mem_read(a, to, n) (reading && (n) > 64 ? slow_read(a, to, n) : mem_read(a, to, n))
#include "../../src/sound.c"
#undef mem_read
#include <math.h>

void mixer_run(Voice *voices, uint32_t count, const uint8_t *bytes, uint32_t at, uint32_t begin, uint32_t end, uint32_t blocks, float *out);
enum { AT = 0x10000000, MOST = 70 * SOUND_HZ };
static Voice voices[RINGS];
static uint8_t memory[RINGS * RING_BYTES];
static uint32_t before = 7 << 20;
static uint64_t clock_now, mixed;
static float (*heard)[2];                   // one for each frame since the start
bool test_open(SoundDevice *d) { *d = (SoundDevice){voices, memory, AT, before}; return true; }
void test_close(void) {}
uint64_t test_time(void) { return clock_now; }

static void begin(void) {
    static const VmConfig small = {.frames = 256, .fast_frames = 2, .nursery_pages = 1, .heap_max = 16 << 20, .swap_path = "sound.swap"};
    mem_start(&small);
    heard = calloc(MOST, sizeof *heard);
    clock_now = 1000000000;
    CHECK(sound_start());
}
static void pass(uint32_t blocks) {         // without a look at the rings
    for (; blocks--; mixed += 128) {
        CHECK(mixed + 128 <= MOST);
        mixer_run(voices, RINGS, memory, AT, AT - before, AT + sizeof memory, 1, heard[mixed]);
        for (int i = 0; i < 256; ++i) CHECK(fabsf(heard[mixed][i]) < 200000);
        clock_now += 2666667;
    }
}
static void slow_read(Ref a, void *to, uint32_t n) { pass(reading); mem_read(a, to, n); }
static void run(uint32_t blocks) { for (; blocks; --blocks) { pass(1); sound_feed(); } }
static uint32_t buffer(uint32_t frames, uint32_t channels, uint32_t bytes, uint32_t hz, int32_t first) {    // counts up, the other side down
    uint32_t n = sound_buffer_new();
    Ref at = native_alloc(frames * channels * bytes + 8);
    for (uint32_t i = 0; i < frames; ++i) for (uint32_t k = 0; k < channels; ++k) {
        int32_t v = first + (int32_t)i;
        if (k) v = -v;
        if (bytes == 1) mem_w8(at + i * channels + k, (uint8_t)(128 + v)); else mem_w16(at + (i * channels + k) * 2, (uint16_t)(int16_t)v);
    }
    CHECK(sound_buffer_fill(n, at, frames * channels * bytes, channels, bytes, hz));
    native_free(at);
    return n;
}
static Source *source(uint32_t b) { Source *s = sound_source_new(); CHECK(s && sound_queue(s, b)); return s; }
static float at(uint64_t i) { return heard[i][0]; }
static uint64_t first_sound(uint64_t i) { while (i < mixed && !at(i)) ++i; return i; }
static uint64_t last_sound(void) { uint64_t i = mixed; while (i && !at(i - 1)) --i; return i; }

static void test_exact(void) {              // longer than three rings
    begin();
    Source *s = source(buffer(30000, 1, 2, 48000, 1));
    sound_play(s);
    CHECK(s->state == SOURCE_PLAYING);
    run(30000 / 128 - 1);
    CHECK(s->state == SOURCE_PLAYING);
    run(4);
    CHECK(s->state == SOURCE_STOPPED && s->played == 30000);
    for (int i = 128; i < 30000; ++i) CHECK(heard[i][0] == i + 1 && heard[i][1] == i + 1);
    CHECK(!at(30000) && last_sound() == 30000);
    s = source(buffer(30000, 2, 2, 48000, 1));
    uint64_t from = mixed;
    sound_play(s);
    run(300);
    for (int i = 128; i < 30000; ++i) CHECK(heard[from + i][0] == i + 1 && heard[from + i][1] == -i - 1);
    CHECK(s->state == SOURCE_STOPPED && last_sound() == from + 30000);
}
static void test_bytes(void) {
    begin();
    Source *s = source(buffer(127, 2, 1, 48000, 1));
    s->loop = true;
    sound_play(s);
    run(300);
    for (int i = 128; i < 38000; ++i) CHECK(heard[i][0] == 256 * (i % 127 + 1) && heard[i][1] == -256 * (i % 127 + 1));
}
static void test_rates(void) {
    static const uint32_t hz[] = {11025, 44100, 192000, 8000};
    static const float pitch[] = {1, 0.5f, 2};
    begin();
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 3; ++k) for (uint32_t sides = 1; sides < 3; ++sides) {
        uint32_t frames = hz[i] / 6, seen = 0;
        uint64_t from = mixed;
        Source *s = source(buffer(frames, sides, 2, hz[i], 100));
        s->pitch = pitch[k];
        sound_play(s);
        uint32_t blocks = (uint32_t)(375 / 6 / pitch[k]);
        run(blocks - 1);
        CHECK(s->state == SOURCE_PLAYING);
        run(6);
        CHECK(s->state == SOURCE_STOPPED);
        for (uint64_t j = from + 129; j < last_sound() - 16; ++j) { if (!(at(j) > at(j - 1))) printf("%d %d %u %f %f %d\n", i, k, sides, at(j - 1), at(j), (int)(j - from)); CHECK(at(j) > at(j - 1)); ++seen; }        // no holes, nothing twice
        CHECK(fabsf((float)seen - 8000 / pitch[k]) < 200);
        sound_source_free(s);
        run(4);
    }
}
static void stall(uint32_t blocks, bool long_sound) {
    begin();
    uint32_t frames = long_sound ? 32000 : 20000;
    Source *s = source(buffer(frames, 1, 2, long_sound ? 8000 : 48000, 1));
    float rate = long_sound ? 1.0f / 6 : 1;
    sound_play(s);
    run(50);
    pass(blocks);
    uint64_t back = mixed;
    sound_feed();
    float where = (float)back * rate;
    if (where >= (float)frames) CHECK(s->state == SOURCE_STOPPED);
    else CHECK(s->state == SOURCE_PLAYING && fabsf((float)s->played - where) < 130);
    run(frames / 128 * (long_sound ? 6 : 1) + 10);
    CHECK(s->state == SOURCE_STOPPED);
    float last = 0;
    for (uint64_t i = 0; i < mixed; ++i) if (at(i)) {
        CHECK(at(i) >= last || (i >= back && i < back + 128) || i < 128);                  // where it comes in again it gets louder for one block
        if (i > 128 && !(i >= back && i < back + 256)) CHECK(fabsf(at(i) - ((float)i * rate + 1)) < 140);
        last = at(i);
    }
    CHECK(fabsf((float)last_sound() - (float)frames / rate) < 300 || where >= (float)frames);
}
static void test_stall_short(void) { stall(19, false); }                   // 50 ms: nothing is lost
static void test_stall_long(void) { stall(75, false); }                    // 200 ms: the ring runs empty
static void test_stall_second(void) { stall(375, false); }                 // the sound is over meanwhile
static void test_stall_part(void) { stall(420, true); }                    // of a slow sound, that goes on
static void test_stall_minute(void) { stall(22500, false); }
static void test_stall_reading(void) {      // the ring runs empty while the next piece is being read
    begin();
    uint32_t b = buffer(14000, 1, 2, 48000, 1);
    for (uint32_t blocks = 56; blocks < 66; ++blocks) for (uint32_t slow = 1; slow < 4; ++slow) {
        uint64_t from = mixed;
        Source *s = source(b);
        sound_play(s);
        pass(blocks);
        reading = slow;
        run(120);
        reading = 0;
        CHECK(s->state == SOURCE_STOPPED);
        uint32_t count = 0;
        for (uint64_t i = from; i < mixed; ++i) count += at(i) != 0;
        CHECK(count > 14000 - 128 * (slow + 6) && last_sound() - from < 14000 + 128 * 6);
        sound_source_free(s);
    }
}
static void test_queue(void) {
    begin();
    Source *s = sound_source_new();
    uint32_t b[4];
    int32_t first = 1;
    for (int i = 0; i < 4; ++i) { uint32_t n = i == 2 ? 100 : 9001; b[i] = buffer(n, 1, 2, 48000, first); first += (int32_t)n; }
    CHECK(sound_queue(s, b[0]) && sound_queue(s, b[1]));
    s->stream = true;
    sound_play(s);
    run(60);
    CHECK(!s->processed);
    run(12);
    CHECK(s->processed == 1 && s->queued == 2);
    CHECK(sound_unqueue(s) == b[0] && !s->processed);
    CHECK(sound_queue(s, b[2]) && sound_queue(s, b[3]));
    run(80);
    CHECK(s->state == SOURCE_PLAYING && s->processed == 2);
    run(50);
    CHECK(s->state == SOURCE_PLAYING);
    run(60);
    CHECK(s->state == SOURCE_STOPPED && s->processed == 3 && s->queued == 3);
    for (int i = 128; i < first - 1; ++i) CHECK(at((uint64_t)i) == i + 1);
    CHECK(last_sound() == (uint64_t)first - 1);
    SoundBuffer left;
    while (s->first) CHECK(sound_unqueue(s));
    for (int i = 0; i < 4; ++i) CHECK(sound_buffer(b[i], &left) && !left.users);
}
static void test_loop(void) {
    begin();
    Source *s = source(buffer(5000, 1, 2, 48000, 1));
    s->loop = true;
    sound_play(s);
    run(500);
    CHECK(s->state == SOURCE_PLAYING && !s->processed);
    for (int i = 128; i < 60000; ++i) CHECK(at((uint64_t)i) == i % 5000 + 1);
    s->loop = false;                        // ends with this round
    run(80);
    CHECK(s->state == SOURCE_STOPPED && last_sound() % 5000 <= 256);
    Source *nothing = source(buffer(0, 1, 2, 48000, 1));
    nothing->loop = true;
    sound_play(nothing);
    CHECK(nothing->state == SOURCE_STOPPED);
}
static void test_loop_queue(void) {         // three buffers, and the loop goes on and off
    begin();
    Source *s = sound_source_new();
    for (int i = 0; i < 3; ++i) CHECK(sound_queue(s, buffer(2000, 1, 2, 48000, 1 + 2000 * i)));
    s->stream = true;
    sound_play(s);
    run(20);
    CHECK(sound_processed(s) == 1 && sound_offset(s) / 2000 == 1);
    sound_loop(s, true);
    CHECK(!sound_processed(s));
    run(40);                                // in the first one again
    CHECK(!sound_processed(s) && sound_offset(s) < 2000);
    run(10);
    CHECK(sound_offset(s) / 2000 == 1);
    sound_loop(s, false);
    CHECK(sound_processed(s) == 1);
    sound_unqueue(s);
    CHECK(sound_offset(s) < 2000);
    run(40);
    CHECK(s->state == SOURCE_STOPPED && sound_processed(s) == 2);
}
static void test_again(void) {              // a new start plays nothing of what was before
    begin();
    Source *s = source(buffer(30000, 1, 2, 48000, 1));
    sound_play(s);
    run(20);
    sound_stop();
    uint64_t from = mixed;
    CHECK(sound_start());
    pass(30);
    CHECK(first_sound(from) == mixed);
}
static void test_pause(void) {
    begin();
    Source *s = source(buffer(30000, 1, 2, 48000, 1));
    sound_play(s);
    run(100);
    sound_pause(s);
    CHECK(s->state == SOURCE_PAUSED);
    run(40);
    CHECK(s->ring < 0 && s->played == 101 * 128);
    uint64_t from = mixed;
    CHECK(last_sound() <= 101 * 128 && at(100 * 128 + 5) > 0);
    sound_play(s);
    run(160);
    CHECK(s->state == SOURCE_STOPPED);
    for (uint64_t i = 128; i < 30000 - 101 * 128; ++i) CHECK(at(from + i) == (float)(101 * 128 + i + 1));
    sound_play(s);                          // paused and going on before the mixer saw it
    run(3);
    sound_pause(s);
    sound_play(s);
    run(300);
    CHECK(s->state == SOURCE_STOPPED);
    sound_rewind(s);
    CHECK(s->state == SOURCE_INITIAL && !s->processed);
}
static void test_loudest(void) {
    begin();
    Source *s[9];
    for (int i = 0; i < 9; ++i) { s[i] = source(buffer(30000, 1, 2, 48000, 1)); s[i]->left = s[i]->right = 0.1f; }
    s[3]->left = s[3]->right = 0.05f;
    for (int i = 0; i < 8; ++i) sound_play(s[i]);
    run(20);
    for (int i = 0; i < 8; ++i) CHECK(s[i]->ring >= 0);
    s[8]->left = 0.5f;
    sound_play(s[8]);
    run(5);
    CHECK(s[8]->ring >= 0 && s[3]->ring < 0 && s[3]->state == SOURCE_PLAYING);
    run(50);
    CHECK(llabs((int64_t)s[3]->played - (int64_t)mixed) < 300);
    sound_halt(s[8]);
    CHECK(s[8]->state == SOURCE_STOPPED);
    run(5);
    CHECK(s[3]->ring >= 0 && llabs((int64_t)s[3]->played - (int64_t)mixed) < 300);
    for (int i = 0; i < 9; ++i) if (i != 3) sound_halt(s[i]);
    run(5);
    CHECK(fabsf(at(mixed - 1) - 0.05f * (float)mixed) < 20);
    run(200);
    CHECK(s[3]->state == SOURCE_STOPPED && llabs((int64_t)last_sound() - 30000) < 300);
}
static void test_numbers(void) {            // the voice's numbers start again when its address would leave the program's memory
    before = 100000;
    begin();
    Source *s = source(buffer(32000, 1, 2, 48000, 1)), *again = source(buffer(32000, 1, 2, 48000, 1));
    s->loop = true;
    sound_play(s);
    run(3000);
    uint32_t breaks = 0, silent = 0;
    for (uint64_t i = 129; i < mixed; ++i) { float d = at(i) - at(i - 1); breaks += d != 1 && d != -31999; silent += !at(i); }
    CHECK(s->state == SOURCE_PLAYING && silent > 0 && silent < 8 * 1300 && breaks < 8 * 400);
    CHECK(llabs((int64_t)s->played - (int64_t)mixed) < 12000);
    (void)again;
}
static void test_freed(void) {              // nothing of a sound is left after its source is gone
    begin();
    uint32_t b = buffer(30000, 1, 2, 48000, 1);
    Source *s = source(b);
    sound_play(s);
    run(10);
    sound_source_free(s);
    sound_buffer_free(b);
    run(3);
    CHECK(last_sound() <= 11 * 128);
    uint32_t c = buffer(1000, 1, 2, 48000, 7);
    CHECK(c == b);
    Source *t = source(c);
    CHECK(t == s);
    uint64_t from = mixed;
    sound_play(t);
    run(20);
    CHECK(first_sound(from) == from && at(from + 500) == 507);
    sound_stop();
}
const Test tests[] = {{"exact", test_exact}, {"bytes", test_bytes}, {"rates", test_rates}, {"stall.short", test_stall_short}, {"stall.long", test_stall_long}, {"stall.second", test_stall_second},
    {"stall.part", test_stall_part}, {"stall.minute", test_stall_minute}, {"stall.reading", test_stall_reading}, {"queue", test_queue}, {"loop", test_loop}, {"loop.queue", test_loop_queue}, {"again", test_again}, {"pause", test_pause}, {"loudest", test_loudest}, {"numbers", test_numbers}, {"freed", test_freed}};
const int test_count = sizeof tests / sizeof *tests;
