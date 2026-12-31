import java.lang.invoke.*;
import java.util.*;

// Method handles and method types as constants, and invokedynamic with bootstrap methods of a program's own.
// The class Sites$Code comes from tests/gen/Odd.java, because javac makes no such code.
public class Sites {
    /** Case n of the generated code. The generated class also has its own instances of these members. */
    public interface Cases { Object run(int n) throws Throwable; }
    public static class Base {
        public int number = 3;
        public static String text = "static";
        public Base() { }
        public Base(int n) { number = n; }
        public String who() { return "base " + number; }
        public static long twice(long v) { return 2 * v; }
    }
    static int made;
    static List<MutableCallSite> kept = new ArrayList<>();
    static String join(Object... all) { return Arrays.toString(all); }

    public static CallSite plain(MethodHandles.Lookup l, String name, MethodType type) throws Exception {
        System.out.println("linking " + name + type + " in " + l.lookupClass());
        return new ConstantCallSite(l.findStatic(Sites.class, name, type));
    }
    public static String two(int a, long b) { return "two " + a + " " + b; }
    public static CallSite one(MethodHandles.Lookup l, String name, MethodType type, String extra) {
        MutableCallSite site = new MutableCallSite(MethodHandles.dropArguments(MethodHandles.constant(String.class, extra + ++made), 0, type.parameterList()));
        kept.add(site);
        return site;
    }
    public static CallSite three(MethodHandles.Lookup l, String name, MethodType type, int a, double b, Class<?> c) {
        return new VolatileCallSite(MethodHandles.dropArguments(MethodHandles.constant(Object.class, a + " " + b + " " + c), 0, type.parameterList()));
    }
    public static CallSite handles(MethodHandles.Lookup l, String name, MethodType type, MethodHandle a, MethodType b, long c, float d) throws Throwable {
        return new ConstantCallSite(MethodHandles.constant(Object.class, a.invoke(c) + " " + b + " " + d));
    }
    public static CallSite rest(MethodHandles.Lookup l, String name, MethodType type, Object... all) {
        return new ConstantCallSite(MethodHandles.constant(Object.class, name + Arrays.toString(all)));
    }
    static int throwing;
    public static CallSite angry(MethodHandles.Lookup l, String name, MethodType type) throws Exception {
        if (++throwing < 3) throw new java.io.IOException("no " + throwing);
        return new ConstantCallSite(MethodHandles.constant(Object.class, "in the end"));
    }
    public static CallSite empty(MethodHandles.Lookup l, String name, MethodType type) { return null; }
    public static CallSite wrong(MethodHandles.Lookup l, String name, MethodType type) { return new ConstantCallSite(MethodHandles.constant(int.class, 1)); }
    public static Object notASite(MethodHandles.Lookup l, String name, MethodType type) { return "text"; }
    static int linked;
    public static CallSite slow(MethodHandles.Lookup l, String name, MethodType type) {
        int n;
        synchronized (Sites.class) { n = ++linked; }
        for (int i = 0; i < 3; ++i) Thread.yield();
        return new ConstantCallSite(MethodHandles.constant(Object.class, n));
    }

    static void again(Cases c, int n) {         // real Java remembers a failure without its cause
        try { System.out.println(n + ": " + c.run(n)); }
        catch (Throwable t) { System.out.println(n + ": " + t); }
    }
    static void show(Cases c, int n) {
        try { System.out.println(n + ": " + c.run(n)); }
        catch (Throwable t) { System.out.print(n + ": "); t.printStackTrace(System.out); }
    }
    public static void main(String[] args) throws Throwable {
        Cases code = (Cases) Class.forName("Sites$Code").newInstance();
        for (int n = 0; n < 5; ++n) show(code, n);                    // method types
        System.out.println((code.run(0) == code.run(0)) + " " + (code.run(5) == code.run(5)));
        Base b = new Base(8);
        System.out.println(((MethodHandle) code.run(5)).invoke(b));
        System.out.println(((MethodHandle) code.run(6)).invoke());
        ((MethodHandle) code.run(7)).invoke(b, 9);
        ((MethodHandle) code.run(8)).invoke("changed");
        System.out.println(b.number + Base.text);
        System.out.println(((MethodHandle) code.run(9)).invoke(b));
        System.out.println(((MethodHandle) code.run(10)).invoke(21L));
        System.out.println(((MethodHandle) code.run(11)).invoke(code));          // invokespecial: Base's method, although Code has its own
        System.out.println(((Base) ((MethodHandle) code.run(12)).invoke(5)).who());
        System.out.println(((MethodHandle) code.run(13)).invoke(Arrays.asList(1, 2, 3)));
        for (int round = 0; round < 2; ++round) for (int n = 20; n < 26; ++n) show(code, n);
        kept.get(0).setTarget(MethodHandles.dropArguments(MethodHandles.constant(String.class, "new target"), 0, Object.class));
        show(code, 21); show(code, 22);
        for (int n = 30; n < 37; ++n) { if (n == 35) again(code, n); else show(code, n); again(code, n); again(code, n); }
        int threads = 2, sites = args.length > 0 ? Integer.parseInt(args[0]) : 100, bad = 0;
        for (int i = 0; i < sites; ++i) {
            Object[] got = new Object[threads];
            Thread[] all = new Thread[threads];
            int n = 100 + i;
            for (int k = 0; k < threads; ++k) { int at = k; (all[k] = new Thread(() -> { try { got[at] = code.run(n); } catch (Throwable t) { got[at] = t; } })).start(); }
            for (Thread t : all) t.join();
            if (!(got[0] instanceof Integer) || !got[0].equals(got[1]) || !got[0].equals(code.run(n))) { ++bad; System.out.println(n + ": " + join(got)); }
        }
        System.out.println(bad + " sites answered differently, " + (linked >= sites) + " " + (linked <= 2 * sites));
    }
}
