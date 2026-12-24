volatile unsigned seed = 0xdeadbeefu;
int popcount(unsigned x) { int n = 0; while (x) { x &= x - 1; n++; } return n; }
unsigned reverse(unsigned x) {
    unsigned r = 0;
    for (int i = 0; i < 32; i++) { r = (r << 1) | (x & 1u); x >>= 1; }
    return r;
}
unsigned mix(unsigned h) { h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16; return h; }
int main(void) {
    unsigned x = seed, acc = 0;
    for (int i = 0; i < 300; i++) { x = mix(x + (unsigned)i); acc += (unsigned)popcount(x) + (reverse(x) & 0xffu); }
    return (int)(acc & 0x7fffffff);
}
