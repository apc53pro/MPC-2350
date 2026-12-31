/* The emulator's clock and instruction counter, as a native Unicorn block
 * hook. mc10_play.py builds and loads it; without a C compiler the Python
 * hook there does the same, some fifty times slower per block.
 *
 *     gcc -O2 -shared -static-libgcc -o blockclock.dll blockclock.c
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef int (*mem_read_fn)(void *uc, uint64_t address, void *bytes, uint64_t size);
struct entry { uint32_t address, size, instructions, pad; uint64_t runs; };
#define SLOTS (1u << 18)
#define BLOCKS (SLOTS / 2)
struct clock {
    double cycles, cpi_text, cpi_fast;
    uint64_t instr_text, instr_fast;
    uint32_t fast_begin, fast_end;
    int32_t profile; uint32_t used;
    mem_read_fn mem_read;
    struct entry *blocks; /* in order of first use */
    uint32_t *table;      /* hash: number of the block + 1 */
};
__declspec(dllexport) struct clock *clock_new(mem_read_fn mem_read)
{
    struct clock *c = calloc(1, sizeof *c);
    c->mem_read = mem_read; c->table = calloc(SLOTS, sizeof *c->table);
    c->blocks = calloc(BLOCKS, sizeof *c->blocks);
    return c;
}
static struct entry *find(struct clock *c, void *uc, uint32_t address, uint32_t size)
{
    uint32_t at = (address * 2654435761u ^ size * 40503u) & (SLOTS - 1);
    struct entry *e;
    for (;; at = (at + 1) & (SLOTS - 1)) {
        if (!c->table[at]) break;
        e = &c->blocks[c->table[at] - 1];
        if (e->address == address && e->size == size) return e;
    }
    uint8_t code[65536]; uint32_t i = 0, n = 0;
    if (size > sizeof code || c->mem_read(uc, address, code, size)) return 0;
    while (i < size) {
        uint32_t half = i + 1 < size ? code[i] | code[i + 1] << 8 : 0;
        i += (half >> 11) >= 0x1d ? 4 : 2; n++;
    }
    if (c->used == BLOCKS) abort();
    e = &c->blocks[c->used++]; c->table[at] = c->used;
    e->address = address; e->size = size; e->instructions = n;
    return e;
}
__declspec(dllexport) void clock_block(void *uc, uint64_t address, uint32_t size, void *data)
{
    struct clock *c = data; struct entry *e = find(c, uc, (uint32_t)address, size);
    if (!e) return;
    if (address >= c->fast_begin && address < c->fast_end)
    { c->cycles += e->instructions * c->cpi_fast; c->instr_fast += e->instructions; }
    else
    { c->cycles += e->instructions * c->cpi_text; c->instr_text += e->instructions; }
    if (c->profile) e->runs++;
}
/* The instructions run at each block address since the last call: up to max
 * pairs (address, instructions). */
__declspec(dllexport) uint32_t clock_take(struct clock *c, uint64_t *out, uint32_t max)
{
    uint32_t i, n = 0;
    for (i = 0; i < c->used; i++) if (c->blocks[i].runs) {
        if (out && n < max) { out[n * 2] = c->blocks[i].address; out[n * 2 + 1] = c->blocks[i].runs * c->blocks[i].instructions; }
        n++; c->blocks[i].runs = 0;
    }
    return n;
}
