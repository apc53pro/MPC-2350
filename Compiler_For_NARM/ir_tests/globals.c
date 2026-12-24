volatile int vz = 0;
int counter;
int total;
int table[16];
int *alias;
volatile int vcount;
struct Pair { int a; int b; };
struct Pair pair;
int helper_calls;
int helper(int x) { helper_calls++; counter += x; return x * 2; }
int via_pointer(int n) {            /* *alias may be counter: no promotion */
    for (int i = 0; i < n; i++) { counter++; *alias += 2; }
    return counter;
}
int array_and_scalar(int n) {       /* table[] writes cannot touch counter */
    for (int i = 0; i < n; i++) { table[i & 15] += i; counter += table[(i * 3) & 15]; }
    return counter;
}
int early_return(int n, int key) {
    for (int i = 0; i < n; i++) { total += i; if (total > key) return i; }
    return -1;
}
int early_break(int n) {
    int i = 0;
    while (i < n) { counter += 3; if (counter % 7 == 0) break; i++; }
    return i;
}
int nested(int n) {
    for (int i = 0; i < n; i++) { total += i; for (int j = 0; j < i; j++) { counter += j; total ^= j; } }
    return total + counter;
}
int with_call(int n) {
    for (int i = 0; i < n; i++) { counter++; total += helper(i); }
    return counter;
}
int volatile_loop(int n) {
    for (int i = 0; i < n; i++) vcount++;
    return vcount;
}
int struct_fields(int n) {
    for (int i = 0; i < n; i++) { pair.a += i; pair.b ^= pair.a; }
    return pair.a + pair.b;
}
int zero_trip(int n) {
    for (int i = 0; i < n; i++) counter = 1000;   /* not executed when n == 0 */
    return counter;
}
int main(void) {
    int z = vz;
    unsigned h = 0;
    alias = &counter;
    h = h * 31u + (unsigned)via_pointer(10 + z);
    alias = &total;
    h = h * 31u + (unsigned)via_pointer(5 + z) + (unsigned)total;
    h = h * 31u + (unsigned)array_and_scalar(40 + z);
    h = h * 31u + (unsigned)early_return(100 + z, 50) + (unsigned)total;
    h = h * 31u + (unsigned)early_return(5 + z, 100000) + (unsigned)total;
    h = h * 31u + (unsigned)early_break(50 + z) + (unsigned)counter;
    h = h * 31u + (unsigned)nested(12 + z);
    h = h * 31u + (unsigned)with_call(9 + z) + (unsigned)helper_calls + (unsigned)total;
    h = h * 31u + (unsigned)volatile_loop(7 + z);
    h = h * 31u + (unsigned)struct_fields(20 + z);
    h = h * 31u + (unsigned)zero_trip(0 + z) + (unsigned)zero_trip(3 + z);
    for (int i = 0; i < 16; i++) h = h * 7u + (unsigned)table[i];
    h = h * 31u + (unsigned)counter + (unsigned)total;
    return (int)(h & 0x7fffffff);
}
