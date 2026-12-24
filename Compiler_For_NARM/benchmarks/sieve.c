volatile int limit = 4000;
unsigned char composite[4001];
int sieve(int n) {
    int count = 0;
    for (int i = 0; i <= n; i++) composite[i] = 0;
    for (int i = 2; i <= n; i++) {
        if (!composite[i]) {
            count++;
            for (int j = i + i; j <= n; j += i) composite[j] = 1;
        }
    }
    return count;
}
int main(void) { return sieve(limit); }
