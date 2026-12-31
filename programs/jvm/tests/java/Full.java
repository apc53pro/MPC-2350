// settings: -Xmx4m
// reference: -Xmx16m
public class Full {
    static class Link { Link next; int[] load = new int[50]; Link(Link n) { next = n; } }
    static Link keep;
    static int fill() { int n = 0; try { for (;;) { keep = new Link(keep); ++n; } } catch (OutOfMemoryError e) { keep = null; return n; } }
    static int large() { int n = 0; Object[] all = new Object[1000]; try { for (;;) all[n++] = new byte[100000]; } catch (OutOfMemoryError e) { return n; } }
    public static void main(String[] args) {
        // How much fits differs between VMs, but freed memory must be usable again.
        int first = fill(), second = fill(); T.i(first > 5000 ? 1 : 0); T.i(second > first / 2 ? 1 : 0);
        byte[] big = new byte[2500000]; big[2499999] = 5; T.i(big.length + big[2499999]); big = null;
        int a = large(), b = large(); T.i(a > 10 ? 1 : 0); T.i(b > a / 2 ? 1 : 0);
        try { T.i(new int[Integer.MAX_VALUE].length); } catch (OutOfMemoryError e) { T.s("too large"); }
        try { T.i(new long[100000000].length); } catch (OutOfMemoryError e) { T.s(e.getMessage()); }
        int third = fill(); T.i(third > first / 2 ? 1 : 0);
    }
}
