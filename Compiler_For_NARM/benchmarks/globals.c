volatile int seed = 9;
int counter;
int histogram[16];
unsigned short samples[200];
int total_energy;
void accumulate(int n) {
    for (int i = 0; i < n; i++) {
        unsigned s = samples[i];
        histogram[s & 15]++;
        counter++;
        total_energy += (int)(s * s >> 4);
    }
}
int main(void) {
    int v = seed;
    for (int i = 0; i < 200; i++) { v = (v * 1309 + 13849) & 0xffff; samples[i] = (unsigned short)v; }
    for (int r = 0; r < 10; r++) accumulate(200);
    int check = counter + total_energy;
    for (int i = 0; i < 16; i++) check = check * 3 + histogram[i];
    return check & 0x7fffffff;
}
