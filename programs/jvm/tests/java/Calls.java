public class Calls {
    interface Named { String name(); default String hello() { return "hello from Named"; } static String fixed() { return "static in interface"; } }
    interface Loud extends Named { default String hello() { return "LOUD"; } }
    interface Other { default String hello() { return "other"; } }
    static abstract class Base implements Named { String kind() { return "base"; } abstract int size(); String both() { return kind() + size(); } private String secret() { return "base secret"; } String reveal() { return secret(); } static String st() { return "Base.st"; } }
    static class One extends Base { public String name() { return "one"; } int size() { return 1; } String secret() { return "one secret"; } static String st() { return "One.st"; } }
    static class Two extends One implements Loud { String kind() { return "two(" + super.kind() + ")"; } int size() { return super.size() + 1; } }
    static class Three extends One implements Loud, Other { public String hello() { return Loud.super.hello() + "+" + Other.super.hello(); } public String toString() { return "three!"; } public int hashCode() { return 333; } }
    static class Late extends Two implements Named { }
    enum Color { RED, GREEN { String extra() { return "green body"; } }; String extra() { return "plain"; } }

    static String concat(String a, String b) { char[] r = new char[a.length() + b.length()]; int n = 0; for (int i = 0; i < a.length(); ++i) r[n++] = a.charAt(i); for (int i = 0; i < b.length(); ++i) r[n++] = b.charAt(i); return new String(r); }
    static long many(int a, long b, double c, float d, byte e, char f, short g, boolean h, String i, long j, double k, int l, int m, int n, int o, int p, long q, long r, long s, double t, double u, float v, int w, int x, int y, int z, Object a1, int a2, long a3, double a4) {
        T.i(a); T.l(b); T.d(c); T.f(d); T.i(e); T.i(f); T.i(g); T.i(h ? 1 : 0); T.s(i); T.l(j); T.d(k); T.i(z); T.s((String) a1); T.i(a2); T.l(a3); T.d(a4);
        return a + b + (long) c + (long) d + e + f + g + j + (long) k + l + m + n + o + p + q + r + s + (long) t + (long) u + (long) v + w + x + y + z + a2 + a3 + (long) a4;
    }
    long manyV(long a, double b, int c, String s) { T.l(a); T.d(b); T.i(c); T.s(s); return a + c; }
    static void show(Named n) { T.s(n.name()); T.s(n.hello()); }
    public static void main(String[] args) {
        Base[] all = {new One(), new Two(), new Three(), new Late()};
        for (Base b : all) { show(b); T.s(b.hello()); T.s(b.kind()); T.i(b.size()); T.s(b.both()); T.s(b.reveal()); T.s(((One) b).secret()); }
        T.s(Named.fixed()); T.s(Base.st()); T.s(One.st()); T.s(Two.st());
        T.l(many(1, 2, 3, 4, (byte) 5, '6', (short) 7, true, "nine", 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, "a1", 27, 28, 29));
        T.l(new Calls().manyV(Long.MAX_VALUE - 5, 2.5, 3, "last"));
        Object three = new Three(); Named n = new Three(); T.s(three.toString()); T.i(three.hashCode()); T.i(n.hashCode()); T.s(n.toString()); T.i(three.equals(n) ? 1 : 0); T.i(three.equals(three) ? 1 : 0);
        T.s(concat("ab", "cd")); int[] copy = new int[]{1, 2, 3}.clone(); T.i(copy.length + copy[2]);
        for (Color c : Color.values()) { T.s(c.extra()); T.i(c.ordinal()); T.s(c.name()); }
        CharSequence q = "sequence"; T.i(q.length()); T.i(q.charAt(2)); Comparable<String> m = "b"; T.i(m.compareTo("a"));
        try { ((Runnable) null).run(); } catch (NullPointerException e) { T.s("null call"); }
    }
}
