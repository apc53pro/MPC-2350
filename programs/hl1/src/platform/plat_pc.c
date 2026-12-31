// plat.h for the PC tests: real files, a fake GPU memory, no input.
#include "plat.h"
#include "plat_pc.h"
#include <stdio.h>
#include <string.h>

uint8_t pc_vram[0x800000];
uint32_t pc_uploaded, pc_pass;
void (*pc_on_upload)(uint32_t address, uint32_t bytes, int during_pass);

uint32_t plat_micros(void) { static uint32_t t; return t += 100; }
int plat_file_size(const char *path, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return FILE_NOT_FOUND;
    fseek(f, 0, SEEK_END);
    *size = (uint32_t)ftell(f);
    fclose(f);
    return 0;
}
int plat_file_read(const char *path, void *to, uint32_t at, uint32_t bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, (long)at, SEEK_SET);
    size_t n = fread(to, 1, bytes, f);
    fclose(f);
    return n == bytes ? 0 : -1;
}
static int upload(uint32_t address, const void *from, uint32_t bytes, int during_pass) {
    if (address < 0x280000 || address & 3 || bytes > sizeof pc_vram || address > sizeof pc_vram - bytes) return -1;
    memcpy(pc_vram + address, from, bytes);
    pc_uploaded += bytes;
    if (pc_on_upload) pc_on_upload(address, bytes, during_pass);
    return 0;
}
int plat_upload(uint32_t address, const void *from, uint32_t bytes) { return upload(address, from, bytes, 0); }
int plat_upload_during_pass(uint32_t address, const void *from, uint32_t bytes) { return upload(address, from, bytes, 1); }

int plat_gpu(unsigned command, const uint32_t *args, unsigned words) {
    if (command == GPU_PASS && words) pc_pass = args[0];
    return 0;
}
