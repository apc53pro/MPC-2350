#include <stdint.h>
#include <stddef.h>

#include "cart.inc"

static uint8_t ram[2048];
static uint8_t buttons[2], joy_shift[2], joy_strobe;

static struct {
    uint8_t nametable[2048], oam[256], palette[32];
    uint8_t ctrl, mask, status, oam_addr, toggle, read_buffer;
    uint16_t addr;
    unsigned scroll, split;
} ppu;

static void apu_write(unsigned reg, uint8_t value);

static unsigned palette_addr(unsigned addr) {
    addr &= 31;
    return (addr & 19) == 16 ? addr - 16 : addr;
}

static uint8_t ppu_read(unsigned reg) {
    if (reg == 2) {
        uint8_t status = ppu.status;
        ppu.toggle = 0;
        ppu.status &= 0x7f;
        return status;
    }
    if (reg == 4) return ppu.oam[ppu.oam_addr];
    if (reg != 7) return 0;
    unsigned addr = ppu.addr & 0x3fff;
    ppu.addr += ppu.ctrl & 4 ? 32 : 1;
    uint8_t previous = ppu.read_buffer;
    if (addr < 0x2000) ppu.read_buffer = chr[addr];
    else ppu.read_buffer = ppu.nametable[addr & 0x7ff];
    return addr >= 0x3f00 ? ppu.palette[palette_addr(addr)] : previous;
}

static void ppu_write(unsigned reg, uint8_t value) {
    switch (reg) {
    case 0: ppu.ctrl = value; break;
    case 1: ppu.mask = value; break;
    case 3: ppu.oam_addr = value; break;
    case 4: ppu.oam[ppu.oam_addr++] = value; break;
    case 5: ppu.toggle ^= 1; break;
    case 6:
        if (!ppu.toggle) ppu.addr = (value & 63) << 8;
        else ppu.addr = (ppu.addr & 0x3f00) | value;
        ppu.toggle ^= 1;
        break;
    case 7: {
        unsigned addr = ppu.addr & 0x3fff;
        if (addr >= 0x3f00) ppu.palette[palette_addr(addr)] = value & 63;
        else if (addr >= 0x2000) ppu.nametable[addr & 0x7ff] = value;
        ppu.addr += ppu.ctrl & 4 ? 32 : 1;
        break;
    }
    }
}

static void ppu_capture_scroll(void) {
    // SMB sets the lower-screen scroll after the sprite-zero wait. The
    // upper part of that same frame uses the unscrolled first nametable.
    ppu.scroll = ram[0x73f] + ((ram[0x778] & 1u) << 8);
    // Sprite 0 starts at $18. Its opaque pixels hit the status bar near
    // the bottom of the tile, and the game delays its scroll write to HBlank.
    ppu.split = ram[0x722] ? 32 : 0;
}

static uint8_t bus_read(uint16_t addr) {
    if (addr < 0x2000) return ram[addr & 0x7ff];
    if (addr < 0x4000) return ppu_read(addr & 7);
    if (addr >= 0x8000) return prg[addr - 0x8000];
    if (addr == 0x4016 || addr == 0x4017) {
        unsigned port = addr & 1;
        if (joy_strobe) return buttons[port] & 1;
        unsigned bit = joy_shift[port] & 1;
        joy_shift[port] = (joy_shift[port] >> 1) | 0x80;
        return bit;
    }
    return 0;
}

static void bus_write(uint16_t addr, uint8_t value) {
    if (addr < 0x2000) ram[addr & 0x7ff] = value;
    else if (addr < 0x4000) ppu_write(addr & 7, value);
    else if (addr == 0x4014) {
        unsigned source = (value & 7) * 256;
        for (unsigned i = 0; i < 256; ++i)
            ppu.oam[(uint8_t)(ppu.oam_addr + i)] = ram[source + i];
    } else if (addr == 0x4016) {
        if (joy_strobe && !(value & 1)) {
            joy_shift[0] = buttons[0];
            joy_shift[1] = buttons[1];
        }
        joy_strobe = value & 1;
    } else if (addr < 0x4018) apu_write(addr - 0x4000, value);
}

static inline unsigned zp_word(uint8_t address) {
    return ram[address] | (ram[(uint8_t)(address + 1)] << 8);
}

#include "game.inc"

static int game_frame(unsigned pad1, unsigned pad2) {
    buttons[0] = pad1;
    buttons[1] = pad2;
    ppu.status |= 0x80;
    return game_code(1);
}
