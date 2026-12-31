// args: quick
// changing: \b\d+ us\b|\b\d+ ms\b|\b\d+ MB\b
/** The program for the first run on the board: is the arithmetic right, and how fast are bytecodes and swapping?
 *  Board            about two minutes on the board
 *  Board quick      a twentieth of it, for the tests
 *  Board one KIND ROUNDS     a single loop, for counting its bytecodes (tools/board_report.py) */
public class Board {
    interface Adder { int add(int a); }
    static final class One implements Adder { int sum; public int add(int a) { return sum += a; } }
    int field;
    static final String[] KINDS = {"empty", "int", "long", "fields", "static-call", "interface-call", "double", "double-divide", "float", "new-array"};
    static int divisor = 1, unit = 1;

    static int next(int s) { return s * 1664525 + 1013904223; }

    // ---- the same sums as on a desktop ----

    static long mix(long h, long v) { h = (h ^ v) * 0x100000001b3L; return h ^ h >>> 29; }
    static long ints() {
        long h = 1; int s = 7;
        for (int i = 0; i < 2000; ++i) {
            int a = s = next(s), b = s = next(s);
            h = mix(h, a + b); h = mix(h, a * b); h = mix(h, a / (b | 1)); h = mix(h, a % (b | 1)); h = mix(h, a >> b); h = mix(h, a >>> b); h = mix(h, a << b ^ a & b);
        }
        return mix(mix(h, Integer.MIN_VALUE / unit), Integer.MIN_VALUE / -unit);
    }
    static long wide(int s) { return (long) next(s) << 32 ^ next(next(s)); }
    static long longs() {
        long h = 2; int s = 7;
        for (int i = 0; i < 1000; ++i) {
            long a = wide(s = next(s)), b = wide(s = next(s)) >> (s & 63) | 1;
            h = mix(h, a + b); h = mix(h, a * b); h = mix(h, a / b); h = mix(h, a % b); h = mix(h, a >> s); h = mix(h, a >>> s); h = mix(h, a << s); h = mix(h, a < b ? 1 : 0);
        }
        return h;
    }
    static long floats() {
        long h = 3; int s = 7;
        for (int i = 0; i < 1000; ++i) {
            float a = Float.intBitsToFloat(s = next(s)), b = Float.intBitsToFloat((i & 3) == 0 ? (s = next(s)) & 0x807fffff : (s = next(s)));    // a quarter with tiny numbers
            for (float v : new float[] {a + b, a - b, a * b, a / b, a % b, b / 3, (float) (double) b, (float) s}) h = mix(h, Float.floatToIntBits(v));
            h = mix(h, (int) a); h = mix(h, (long) b); h = mix(h, a < b ? 1 : a > b ? 2 : 3);
        }
        return h;
    }
    static long doubles() {
        long h = 4; int s = 7;
        for (int i = 0; i < 1000; ++i) {
            double a = Double.longBitsToDouble(wide(s = next(s))), b = Double.longBitsToDouble((i & 3) == 0 ? wide(s = next(s)) & 0x800fffffffffffffL : wide(s = next(s)));
            for (double v : new double[] {a + b, a - b, a * b, a / b, a % b, b / 3, (double) (float) a, (double) s, Math.sqrt(Math.abs(a)), Math.floor(s / 7.0)}) h = mix(h, Double.doubleToLongBits(v));
            h = mix(h, (int) a); h = mix(h, (long) b); h = mix(h, a < b ? 1 : a > b ? 2 : 3);
        }
        return h;
    }
    static void check() {
        long[] got = {ints(), longs(), floats(), doubles()}, want = {INTS, LONGS, FLOATS, DOUBLES};
        String[] names = {"int", "long", "float", "double"};
        String wrong = "";
        for (int i = 0; i < 4; ++i) if (got[i] != want[i]) wrong += " " + names[i] + " " + Long.toHexString(got[i]);
        System.out.println(wrong.isEmpty() ? "numbers ok" : "numbers WRONG:" + wrong);
    }

    // ---- speed ----

    static int identity(int a) { return a; }
    static double run(int kind, int n) {
        int a = 7, b = 3; long l = 5; double d = 1; float f = 1;
        Board o = new Board(); int[] array = new int[64]; Adder adder = new One();
        switch (kind) {
        case 0: for (int i = 0; i < n; ++i) {} break;
        case 1: for (int i = 0; i < n; ++i) { a = a * 31 + i; b ^= a >>> 5; } break;
        case 2: for (int i = 0; i < n; ++i) { l = l * 31 + i; l ^= l >>> 5; } break;
        case 3: for (int i = 0; i < n; ++i) { o.field += i; array[i & 63] += o.field; } break;
        case 4: for (int i = 0; i < n; ++i) a += identity(i); break;
        case 5: for (int i = 0; i < n; ++i) a += adder.add(i); break;
        case 6: for (int i = 0; i < n; ++i) d = d * 0.999 + 0.5; break;
        case 7: for (int i = 0; i < n; ++i) d = 1000.0 / (d + 0.5); break;
        case 8: for (int i = 0; i < n; ++i) f = f * 0.999f + 0.5f; break;
        case 9: for (int i = 0; i < n; ++i) a += new int[4].length; break;
        }
        return a + b + l + d + f + array[5];
    }
    static void speed() {
        for (int k = 0; k < KINDS.length; ++k) {
            int n = (k == 9 ? 50000 : 200000) / divisor;
            long start = System.nanoTime();
            double result = run(k, n);
            long micros = (System.nanoTime() - start) / 1000;
            System.out.println("speed " + KINDS[k] + " " + n + " rounds " + micros + " us");
            if (result != result) System.out.println("not a number");
        }
    }

    // ---- more memory than there is ----

    static void swap() {
        int count = 2048 / divisor, near = 500 / divisor;
        int[][] all = new int[count][];
        long start = System.nanoTime(), sum = 0;
        for (int i = 0; i < count; ++i) { all[i] = new int[1021]; for (int k = 0; k < 1021; k += 20) all[i][k] = i; }        // 4 KB each
        start = told("fill", count, start);
        for (int i = 0; i < count; ++i) for (int k = 0; k < 1021; k += 20) sum += all[i][k];
        start = told("order", count, start);
        int s = 7;
        for (int i = 0; i < near; ++i) { s = next(s); int at = (s >>> 8) % count; if (all[at][1020] != at) System.out.println("block " + at + " is WRONG"); }
        told("random", near, start);
        System.out.println(sum == 52L * count * (count - 1) / 2 ? "memory ok" : "memory WRONG: " + sum);
    }
    static long told(String what, int blocks, long start) {
        System.out.println("swap " + what + " " + blocks + " blocks " + (System.nanoTime() - start) / 1000000 + " ms");
        return System.nanoTime();
    }

    // ---- classes from /java/lib/rt.jar on the card ----

    static void library() {
        for (String name : new String[] {"java.util.Observable", "java.util.TimerTask"}) {      // the first also reads the jar's directory
            long start = System.nanoTime();
            try {
                Class.forName(name);
                System.out.println("load " + name + " " + (System.nanoTime() - start) / 1000000 + " ms");
            } catch (ClassNotFoundException e) { System.out.println("no library on the card"); return; }
        }
    }

    public static void main(String[] args) {
        if (args.length == 3) {
            for (int k = 0; k < KINDS.length; ++k) if (KINDS[k].equals(args[1])) run(k, Integer.parseInt(args[2]));
            return;
        }
        if (args.length == 1) divisor = 20;
        System.out.println("hello from the board");
        System.out.println("Java " + System.getProperty("java.specification.version") + ", at most " + (Runtime.getRuntime().maxMemory() >> 20) + " MB of objects");
        check();
        speed();
        swap();
        library();
        System.out.println("done");
    }
    static final long INTS = 0xccfb31004b0d550aL, LONGS = 0x74686d24a684e6ddL, FLOATS = 0x3cda10ad236d9103L, DOUBLES = 0x219fc13218c2ae92L;
}
