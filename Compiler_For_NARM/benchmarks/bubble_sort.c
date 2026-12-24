volatile unsigned seed = 777;
int values[128];
void sort(int *a, int n) {
    for (int i = 0; i < n - 1; i++) {
        for (int j = 0; j < n - 1 - i; j++) {
            if (a[j] > a[j + 1]) { int t = a[j]; a[j] = a[j + 1]; a[j + 1] = t; }
        }
    }
}
int main(void) {
    unsigned x = seed;
    for (int i = 0; i < 128; i++) { x = x * 1664525u + 1013904223u; values[i] = (int)(x >> 16) - 30000; }
    sort(values, 128);
    int check = 0;
    for (int i = 0; i < 128; i++) check = check * 31 + values[i];
    return check & 0x7fffffff;
}
