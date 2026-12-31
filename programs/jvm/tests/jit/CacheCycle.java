/** A short SRAM cache must reuse addresses while calls and their targets
 * move independently. The first call to late() resolves a new site. */
public class CacheCycle {
    static int a(int x) { return x * 3 + 5; }
    static int b(int x) { return (x >>> 2) ^ 19; }
    static int c(int x) { return x + (x << 7); }
    static int d(int x) { return x * 17 - 71; }
    static int e(int x) { return (x << 3) ^ (x >>> 3); }
    static int f(int x) { return x * 13 + 67; }
    static int late(int x) { return x - 31; }
    static int caller(int x, int pass) {
        if (pass > 4) x = late(x);
        return a(x) ^ c(x);
    }
    public static void main(String[] args) {
        int x = 1;
        for (int pass = 0; pass < 24; ++pass) {
            for (int i = 0; i < 32; ++i) x = caller(x, pass);
            for (int i = 0; i < 32; ++i) x = b(x);
            for (int i = 0; i < 32; ++i) x = d(x);
            for (int i = 0; i < 32; ++i) x = e(x);
            for (int i = 0; i < 32; ++i) x = f(x);
            T.i(x);
        }
    }
}
