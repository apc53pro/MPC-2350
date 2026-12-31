/** Two trip counts with identical startup, for the emulator instruction counter. */
public class Loops {
    static int mix(int a, int b) { int c = a ^ b >>> 3; return c * 31 + (a & 255); }
    static int ints(int n) {
        int a = 7, b = 3;
        for (int i = 0; i < n; ++i) { a = a * 31 + i; b ^= a >>> 5; }
        return a + b;
    }
    static int calls(int n) {
        int a = 7;
        for (int i = 0; i < n; ++i) a += mix(i, a);
        return a;
    }
    int field;
    static int fields(int n) {
        Loops o = new Loops();
        int[] a = new int[64];
        for (int i = 0; i < n; ++i) { o.field += i; a[i & 63] += o.field; }
        return a[5] + o.field;
    }
    public static void main(String[] args) {
        if (args.length == 6) for (;;) {}  // emulator close-event test
        int n = (args.length & 1) == 0 ? 1100 : 11100;
        T.i(args.length < 2 ? ints(n) : args.length < 4 ? calls(n) : fields(n));
    }
}
