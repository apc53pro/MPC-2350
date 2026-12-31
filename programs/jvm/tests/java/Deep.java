public class Deep {
    static int count;
    static long sum(int n) { return n == 0 ? 0 : n + sum(n - 1); }
    static void endless() { ++count; endless(); }
    static int endlessFinally(int n) { try { return endlessFinally(n + 1) + 1; } finally { count = n; } }
    static synchronized int locked(int n) { return n == 0 ? 0 : 1 + locked(n - 1); }
    Object self() { return new Deep().self(); }
    public static void main(String[] args) {
        T.l(sum(1000)); T.l(sum(5000));
        for (int i = 0; i < 3; ++i) { count = 0; try { endless(); } catch (StackOverflowError e) { T.s("overflow"); T.i(count > 2000 ? 1 : 0); T.i(e.getStackTrace().length); } }
        try { endlessFinally(0); } catch (StackOverflowError e) { T.i(count); }
        try { new Deep().self(); } catch (StackOverflowError e) { T.s(e.getMessage()); }
        T.i(locked(1000)); synchronized (Deep.class) { T.i(locked(40)); } T.l(sum(3000));
    }
}
