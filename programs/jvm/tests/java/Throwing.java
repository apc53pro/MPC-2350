public class Throwing {
    static class Mine extends Exception { final int code; Mine(int code) { super("mine " + code); this.code = code; } }
    int field; static int zero = 0; static Object nothing = null; static Throwing none = null; static int[] noArray = null;
    static void what(int k) throws Exception {
        int[] a = new int[3]; Object o = "text"; Object[] strings = new String[2];
        switch (k) {
        case 0: T.i(none.field); break;
        case 1: none.field = 1; break;
        case 2: T.i(noArray[0]); break;
        case 3: noArray[0] = 1; break;
        case 4: T.i(noArray.length); break;
        case 5: nothing.toString(); break;
        case 6: synchronized (nothing) { T.i(6); } break;
        case 7: T.i(a[-1]); break;
        case 8: T.i(a[3]); break;
        case 9: a[Integer.MAX_VALUE] = 1; break;
        case 10: a = new int[zero - 5]; break;
        case 11: T.i(1 / zero); break;
        case 12: T.i(1 % zero); break;
        case 13: T.l(1L / zero); break;
        case 14: T.l(1L % zero); break;
        case 15: T.i(((Integer) o).intValue()); break;
        case 16: strings[0] = o; strings[1] = new Object(); break;
        case 17: throw new Mine(17);
        case 18: throw (Exception) nothing;
        case 19: Object[][] m = new Object[2][zero - 1]; break;
        case 20: Object x = (Runnable[]) (Object) strings; break;
        case 21: "abc".charAt(5); break;
        case 22: Object[] n = new Object[-3]; break;
        case 23: Object y = (int[]) o; break;
        default: throw new Error("default");
        }
    }
    static int order(int k) {
        int r = 0;
        try { try { r += 1; if (k == 1) throw new RuntimeException("inner"); if (k == 2) return r; if (k == 3) T.i(1 / zero); r += 2; } finally { r += 10; T.i(r); if (k == 4) return -r; } r += 100; }
        catch (ArithmeticException e) { r += 1000; T.s(e.getMessage()); }
        catch (RuntimeException e) { r += 2000; T.s(e.getMessage()); try { throw new IllegalStateException("again", e); } catch (IllegalStateException f) { T.s(f.getMessage()); T.s(f.getCause().getMessage()); } finally { r += 5; } }
        finally { r += 10000; }
        return r;
    }
    static void deep(int n) throws Mine { if (n == 0) throw new Mine(n); try { deep(n - 1); } finally { zero = 0; } }
    static void rethrow() throws Mine { try { deep(3); } catch (Mine m) { T.i(m.code); throw m; } }
    static void trace(Throwable t) { for (; t != null; t = t.getCause()) { T.s(t.toString()); for (StackTraceElement e : t.getStackTrace()) T.s(e.toString()); } }
    static class Bad { Bad(int n) { T.i(5 / n); } }
    public static void main(String[] args) {
        for (int k = 0; k <= 24; ++k) try { what(k); T.s("nothing thrown"); } catch (Throwable t) { T.i(k); T.s(t.getClass().getName()); T.s(t.getMessage()); trace(t); }
        for (int k = 0; k < 5; ++k) T.i(order(k));
        try { rethrow(); } catch (Mine m) { trace(m); }
        try { new Bad(0); } catch (ArithmeticException e) { trace(e); }
        try { try { throw new Mine(1); } catch (Mine m) { throw new RuntimeException("outer", m); } } catch (RuntimeException e) { trace(e); }
        try { System.arraycopy(new int[1], 0, new int[1], 1, 1); } catch (IndexOutOfBoundsException e) { StackTraceElement[] s = e.getStackTrace(); T.s(s[0].toString()); T.i(s.length); }
        String s = null; T.s("x" + s + 1 + 2L + 'c' + true);
    }
}
