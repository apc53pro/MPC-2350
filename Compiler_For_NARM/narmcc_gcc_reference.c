/*
 * Small GCC oracle for NARMCC's Cortex-M33 ABI and code-generation tests.
 * This file is not part of either compiler.  build_narmcc.ps1 may compile it
 * to assembly when checking that NARMCC follows ordinary AAPCS32 behavior.
 */
typedef signed char int8;
typedef unsigned char uint8;
typedef signed short int16;
typedef unsigned short uint16;
typedef unsigned int uint;

struct MixedLayout {
    uint8 a;
    uint16 b;
    int c;
};

struct PackedFlags {
    unsigned int code : 3;
    signed int delta : 5;
};

unsigned int bitfield_read_u(struct PackedFlags *p) { return p->code; }
int bitfield_read_s(struct PackedFlags *p) { return p->delta; }
void bitfield_write_u(struct PackedFlags *p, unsigned int value) { p->code = value; }
void bitfield_write_s(struct PackedFlags *p, int value) { p->delta = value; }

int load_i8(const int8 *p) { return *p; }
uint load_u8(const uint8 *p) { return *p; }
int load_i16(const int16 *p) { return *p; }
uint load_u16(const uint16 *p) { return *p; }

void store_narrow(uint8 *a, uint16 *b, uint x) {
    *a = (uint8)x;
    *b = (uint16)x;
}

int index_i32(const int *p, int i) { return p[i]; }
uint index_u8(const uint8 *p, int i) { return p[i]; }

int signed_arithmetic(int a, int b) {
    return (a + b) ^ (a - b) ^ (a * b) ^ (a / b) ^ (a % b);
}

uint unsigned_arithmetic(uint a, uint b) {
    return (a / b) ^ (a % b) ^ (a << (b & 31u)) ^ (a >> (b & 31u));
}

int signed_relations(int a, int b) {
    return (a < b) + (a <= b) + (a > b) + (a >= b) + (a == b) + (a != b);
}

int unsigned_relations(uint a, uint b) {
    return (a < b) + (a <= b) + (a > b) + (a >= b);
}

float float_arithmetic(float a, float b) {
    return (a * b + 1.25f) / b;
}

int float_compare_and_convert(float a, int b) {
    return a < (float)b;
}
int float_eq(float a, float b) { return a == b; }
int float_ne(float a, float b) { return a != b; }
int float_lt(float a, float b) { return a < b; }
int float_le(float a, float b) { return a <= b; }
int float_gt(float a, float b) { return a > b; }
int float_ge(float a, float b) { return a >= b; }

int call_six(int (*fn)(int, int, int, int, int, int),
             int a, int b, int c, int d, int e, int f) {
    return fn(a, b, c, d, e, f);
}

int mixed_layout_size(void) { return sizeof(struct MixedLayout); }
int mixed_layout_b_offset(void) {
    struct MixedLayout value;
    return (int)((char *)&value.b - (char *)&value);
}
