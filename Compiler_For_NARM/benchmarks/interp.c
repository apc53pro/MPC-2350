volatile int seed = 1;
unsigned char program[64];
int run(const unsigned char *code, int steps) {
    int acc = 0, x = 0, pc = 0;
    for (int s = 0; s < steps; s++) {
        int op = code[pc];
        switch (op & 7) {
            case 0: acc += op >> 3; break;
            case 1: acc -= x; break;
            case 2: x = acc ^ (op << 2); break;
            case 3: acc = acc * 3 + 1; break;
            case 4: if (acc & 1) pc = (pc + 2) & 63; break;
            case 5: acc = acc >> 1; break;
            case 6: x += 7; break;
            default: acc ^= x; break;
        }
        pc = (pc + 1) & 63;
    }
    return acc ^ x;
}
int main(void) {
    int v = seed;
    for (int i = 0; i < 64; i++) { v = v * 1103515245 + 12345; program[i] = (unsigned char)((unsigned)v >> 20); }
    return run(program, 5000) & 0x7fffffff;
}
