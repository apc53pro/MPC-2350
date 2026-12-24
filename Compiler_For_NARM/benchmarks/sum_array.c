volatile unsigned seed = 12345;
unsigned data[256];
unsigned sum_array(unsigned *p, int n) {
    unsigned s = 0;
    for (int i = 0; i < n; i++) s += p[i];
    return s;
}
int main(void) {
    unsigned x = seed;
    for (int i = 0; i < 256; i++) { x = x * 1103515245u + 12345u; data[i] = x >> 8; }
    unsigned total = 0;
    for (int r = 0; r < 20; r++) total += sum_array(data, 256) + r;
    return (int)(total & 0x7fffffff);
}
