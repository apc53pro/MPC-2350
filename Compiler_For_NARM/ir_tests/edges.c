volatile int vz = 0;
int g;
int arr[32];
unsigned char bytes[40];
int do_once(int start, int n) { int i = start; do { g++; i++; } while (i < n); return i; }
int count_up(int n) { int c = 0; for (int i = 0; i < n; i++) c += 3; return c; }
int count_le(int n) { int c = 0; for (int i = 2; i <= n; i++) c++; return c; }
unsigned count_u(unsigned n) { unsigned c = 0; for (unsigned i = 1; i < n; i++) c += i & 1u; return c; }
int sum_down(int n) { int s = 0; for (int i = n - 1; i >= 0; i--) s = s * 3 + arr[i]; return s; }
int sum_stride(int n) { int s = 0; for (int i = 0; i < n; i += 3) s += arr[i] ^ i; return s; }
int sum_pair(int n) { int s = 0; for (int i = 0; i + 1 < n; i++) s += arr[i] - arr[i + 1]; return s; }
int walk(unsigned char *p, int n) { int s = 0; while (n-- > 0) s = s * 5 + *p++; return s; }
int copy_bytes(unsigned char *d, const unsigned char *s, int n) { for (int i = 0; i < n; i++) d[i] = s[i] + 1; return d[n - 1]; }
int nested(int n) { int s = 0; for (int i = 0; i < n; i++) for (int j = 0; j < i; j++) s += arr[j] * i; return s; }
int early(int n, int key) { for (int i = 0; i < n; i++) if (arr[i] == key) return i; return -1; }
int after(int n) { int i; for (i = 0; i < n; i++) if (arr[i] > 50) break; return i * 100 + arr[i & 31]; }
int main(void) {
    int z = vz;
    for (int i = 0; i < 32; i++) arr[i] = (i * 37 + 11) % 97 - 20;
    for (int i = 0; i < 40; i++) bytes[i] = (unsigned char)(i * 13 + 7);
    unsigned h = 0;
    h = h * 31u + (unsigned)do_once(10 + z, 5 + z);
    h = h * 31u + (unsigned)do_once(1 + z, 5 + z);
    h = h * 31u + (unsigned)count_up(0 + z) + (unsigned)count_up(-5 + z) + (unsigned)count_up(7 + z);
    h = h * 31u + (unsigned)count_le(1 + z) + (unsigned)count_le(2 + z) + (unsigned)count_le(9 + z);
    h = h * 31u + count_u(0u + z) + count_u(1u + z) + count_u(100u + z);
    h = h * 31u + (unsigned)sum_down(32 + z) + (unsigned)sum_down(0 + z);
    h = h * 31u + (unsigned)sum_stride(32 + z) + (unsigned)sum_stride(1 + z);
    h = h * 31u + (unsigned)sum_pair(32 + z) + (unsigned)sum_pair(1 + z);
    h = h * 31u + (unsigned)walk(bytes, 40 + z) + (unsigned)walk(bytes, 0 + z);
    h = h * 31u + (unsigned)copy_bytes(bytes, bytes + 5, 30 + z);
    h = h * 31u + (unsigned)nested(20 + z);
    h = h * 31u + (unsigned)early(32 + z, arr[17]) + (unsigned)early(32 + z, 1000);
    h = h * 31u + (unsigned)after(32 + z) + (unsigned)after(3 + z);
    h = h * 31u + (unsigned)g;
    return (int)(h & 0x7fffffff);
}
