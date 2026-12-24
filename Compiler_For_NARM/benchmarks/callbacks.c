volatile int seed = 2;
int add_op(int a, int b) { return a + b; }
int sub_op(int a, int b) { return a - b; }
int mul_op(int a, int b) { return a * b + 1; }
int xor_op(int a, int b) { return a ^ b; }
int apply(int (*f)(int, int), int a, int b) { return f(a, b); }
int six(int a, int b, int c, int d, int e, int f) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f; }
int main(void) {
    int (*ops[4])(int, int);
    ops[0] = add_op; ops[1] = sub_op; ops[2] = mul_op; ops[3] = xor_op;
    int acc = seed;
    for (int i = 0; i < 400; i++) {
        acc = apply(ops[i & 3], acc, i) & 0xffffff;
        acc += six(i, acc & 7, i >> 2, 3, acc >> 20, i & 1);
    }
    return acc & 0x7fffffff;
}
