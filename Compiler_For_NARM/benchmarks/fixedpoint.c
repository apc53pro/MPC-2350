volatile int seed = 3;
int isqrt(unsigned v) {
    unsigned r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (int)r;
}
int mandel(int cx, int cy) {
    int x = 0, y = 0, i = 0;
    while (i < 32) {
        int xx = (x * x) >> 12, yy = (y * y) >> 12;
        if (xx + yy > (4 << 12)) break;
        int xy = (x * y) >> 11;
        x = xx - yy + cx; y = xy + cy; i++;
    }
    return i;
}
int main(void) {
    int total = 0;
    for (int py = 0; py < 16; py++)
        for (int px = 0; px < 24; px++)
            total += mandel((px - 16) * 700 + seed, (py - 8) * 700);
    for (int k = 1; k < 200; k++) total += isqrt((unsigned)(k * k * 37 + seed));
    return total;
}
