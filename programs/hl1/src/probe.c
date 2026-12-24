// Hardware speed test: SD reads, uploads, and flash, PSRAM and SRAM access.
// Results go to the screen and to /hl/probe.txt.
#include "platform/plat.h"
#include "render/text.h"

enum { RUNS = 64, MAX_READ = 128 * 1024, LINES = 9 };
static const char MAP[] = "/hl/maps/c1a0.hlp";
static uint32_t buffer[MAX_READ / 4], sample[RUNS];
static char lines[LINES][TEXT_COLUMNS + 24];
static int line_count;
static volatile uint32_t sink;

static uint32_t random_state = 2463534242u;
static uint32_t next_random(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    return random_state ^= random_state << 5;
}

static void report(const char *name, int ok) {
    for (int i = 1; i < RUNS; ++i)
        for (int j = i; j && sample[j - 1] > sample[j]; --j) {
            uint32_t t = sample[j]; sample[j] = sample[j - 1]; sample[j - 1] = t;
        }
    char *p = text_put(lines[line_count++], name);
    if (!ok) { text_put(p, ": failed"); return; }
    p = text_number(text_put(p, ": "), (int)sample[RUNS / 2]);
    text_put(text_number(text_put(p, " us, worst "), (int)sample[RUNS - 1]), "");
}

static void probe_read(const char *name, uint32_t bytes, uint32_t file_bytes) {
    int ok = file_bytes > bytes;
    for (int i = 0; ok && i < RUNS; ++i) {
        uint32_t at = next_random() % (file_bytes - bytes) & ~3u, start = plat_micros();
        ok = plat_file_read(MAP, buffer, at, bytes) == 0;
        sample[i] = plat_micros() - start;
    }
    report(name, ok);
}

#define WORK(name, place) place static uint32_t name(uint32_t x) { \
    for (int i = 0; i < 10000; ++i) x = (x ^ (uint32_t)i) * 16777619u + (x >> 7); return x; }
WORK(work_flash, __attribute__((noinline)))
WORK(work_sram, HL_HOT)

static void probe_code(const char *name, uint32_t (*work)(uint32_t)) {
    for (int i = 0; i < RUNS; ++i) {
        uint32_t start = plat_micros();
        sink = work(i);
        sample[i] = plat_micros() - start;
    }
    report(name, 1);
}

// 10,000 reads, each in another cache line, so almost none hit the cache.
static void probe_psram(void) {
    for (int i = 0; i < RUNS; ++i) {
        uint32_t start = plat_micros(), x = 0, at = i;
        for (int j = 0; j < 10000; ++j, at = (at + 1031) & (MAX_READ / 4 - 1)) x += buffer[at];
        sink = x;
        sample[i] = plat_micros() - start;
    }
    report("10000 PSRAM reads", 1);
}

int main(void) {
    const char *busy = "Testing speed, about 20 seconds...";
    if (text_upload() || text_screen(&busy, 1)) return 1;
    uint32_t file_bytes = 0;
    plat_file_size(MAP, &file_bytes);
    probe_read("SD read 4 KB", 4096, file_bytes);
    probe_read("SD read 32 KB", 32768, file_bytes);
    probe_read("SD read 128 KB", MAX_READ, file_bytes);
    int ok = 1;
    for (int i = 0; ok && i < RUNS; ++i) {
        uint32_t start = plat_micros();
        ok = plat_upload(0x300000, buffer, 65536) == 0;
        sample[i] = plat_micros() - start;
    }
    report("Upload 64 KB", ok);
    probe_code("10000 steps, flash code", work_flash);
    probe_code("10000 steps, SRAM code", work_sram);
    probe_psram();

    static char file[LINES * (TEXT_COLUMNS + 24)];
    char *p = file;
    for (int i = 0; i < line_count; ++i) p = text_put(text_put(p, lines[i]), "\n");
    ok = plat_file_write("/hl/probe.txt", file, 0, (uint32_t)(p - file)) == 0;
    text_put(lines[line_count++], ok ? "Saved to /hl/probe.txt" : "Could not save /hl/probe.txt");
    text_put(lines[line_count++], "Press Escape to exit");
    const char *shown[LINES];
    for (int i = 0; i < line_count; ++i) shown[i] = lines[i];
    if (text_screen(shown, line_count)) return 1;
    while (!plat_key(KEY_ESCAPE)) {
        if (plat_focus_event() == FOCUS_GAINED && (text_upload() || text_screen(shown, line_count))) return 1;
        plat_sleep(20);
    }
    return 0;
}
