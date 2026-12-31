/** For test_gc.c: the same slot holds a number on one path and a reference on the other. */
public class Merge {
    static int merge(boolean b, Object o) { if (b) { int x = 5; T.i(x); } else { String x = "a"; T.s(x); } T.l(9); return 0; }
    static int loop(Object o, int n) { Object p = null; while (n > 0) { T.i(n); p = o; --n; } T.s((String) p); try { T.f(1); p = "x"; T.d(2); } catch (RuntimeException e) { T.l(3); } return 1; }
}
