/** Stress transitions between compiled frames, interpreted frames and the collector. */
public class Compiled {
    interface Apply { long apply(long v); }
    static class Next extends Compiled implements Apply {
        public long apply(long v) { return v * 33 + n; }
        int step(int v) { return v - n; }
    }
    static class Other extends Compiled implements Apply {
        public long apply(long v) { return v ^ (v >>> 13); }
    }
    static Compiled saved;
    static long total;
    Compiled link;
    int n;
    int step(int v) { return v + n; }
    private int privateStep(int x) { return step(x) + n; }
    static int recurse(int n) { return n == 0 ? 7 : n * 31 ^ recurse(n - 1); }
    static long twice(long v) { return v + v; }
    static long chain(Compiled o, Apply a, long v, int k) {
        return twice(a.apply(v)) + o.privateStep(k);
    }
    static int throwing(int[] a, int i, int d) {
        // A failing access or divide must see all the operands exactly once.
        return (a[i] += 19) / d;
    }
    static int guards(int[] a) {
        int s = 0;
        for (int k = 0; k < 80; ++k) {
            try {
                s += throwing(k == 75 ? null : a, k == 76 ? -1 : k == 77 ? a.length : k, k == 78 ? 0 : 7);
            } catch (NullPointerException e) { s += 100; }
            catch (ArrayIndexOutOfBoundsException e) { s ^= k; }
            catch (ArithmeticException e) { s -= a[k]; }
        }
        return s;
    }
    static void remember(Compiled[] objects, Compiled holder, Compiled v, int i) {
        holder.link = v;
        saved = v;
        objects[i] = v;
    }
    static int roots() {
        Compiled holder = new Compiled();
        Compiled[] objects = new Next[2500];
        for (int i = 0; i < 70; ++i) {
            Next v = new Next();
            v.n = i;
            remember(objects, holder, v, i * 34);
            byte[] pressure = new byte[1800];
            pressure[i] = (byte) i;
            if (saved != holder.link || saved.n != pressure[i]) return -1;
        }
        try { remember(objects, holder, new Other(), 0); }
        catch (ArrayStoreException expected) { holder.n = 1; }
        for (int i = 0; i < 70; ++i) holder.n = holder.n * 31 + objects[i * 34].n;
        return holder.n;
    }
    static int switcher(int i) {
        switch (i & 3) {
        case 0: return i;
        case 1: return 4;
        case 2: return -3;
        default:
            switch (i) { case 3: return 1; case 255: return 2; case 8191: return 3; default: return i ^ 7; }
        }
    }
    public static void main(String[] args) {
        Compiled[] pair = {new Next(), new Other()};
        long[] wide = new long[1501];
        short[] shorts = new short[3003];
        int[] a = new int[9000];
        for (int i = 0; i < 12003; ++i) {
            Compiled o = pair[i & 1];
            o.n = i;
            total += chain(o, (Apply)o, total, i);
            int at = (i * 997) % wide.length;
            wide[at] ^= total;
            shorts[at] += (short)(total >>> i);
            a[i % a.length] ^= (int)(wide[at] + shorts[at]);
        }
        T.l(total);
        T.i(recurse(270));
        T.i(roots());
        T.i(guards(a));
        int s = 0;
        for (int i = 0; i < a.length; ++i) s = 31 * s + a[i] + switcher(i);
        T.i(s);
    }
}
