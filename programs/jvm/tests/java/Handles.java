import java.lang.invoke.*;
import java.util.*;

// Method handles of all kinds, and what the library builds from them.
public class Handles {
    int x = 5; static long s = 7;
    int add(int a, long b) { return a + (int) b + x; }
    static String join(String a, Object b) { return a + ":" + b; }
    public interface Shape { double area(double k); }
    public static class Sq implements Shape { public double area(double k) { return k * 2; } }
    static String none() { return "none"; }
    static String five(byte a, long b, char c, double d, String e) { return a + " " + b + " " + c + " " + d + " " + e; }
    static String twenty(int a, long b, double c, int d, long e, double f, int g, long h, double i, int j, long k, double l, int m, long n, double o, int p, long q, double r, int s, String t) {
        return a + b + c + d + e + f + g + h + i + j + k + l + m + n + o + p + q + r + s + t; }
    private String secret(String s) { return "secret " + s + x; }
    static String many(String a, Object... more) { return a + Arrays.toString(more); }
    static boolean flag(byte b, short s, char c, boolean z) { return z && b == -1 && s == -2 && c == 65535; }
    static byte small(int v) { return (byte) v; }
    synchronized int locked(int v) { return Thread.holdsLock(this) ? v : -1; }
    public String toString() { return "a Handles"; }
    public interface Greets { default String greet(String who) { return "hello " + who; } }
    public static class Polite implements Greets { public String greet(String who) { return "dear " + who; }
        static MethodHandle above() throws Exception { return MethodHandles.lookup().findSpecial(Object.class, "toString", MethodType.methodType(String.class), Polite.class); } public String toString() { return "polite"; } }
    public static class Plain implements Greets { }
    public static abstract class Half implements Shape { }
    static int depth;
    static MethodHandle self;
    static void deep(long a, Object b) throws Throwable { ++depth; self.invokeExact(a + 1, b); }
    static void bang(int i) { throw new IllegalStateException("bang " + i); }
    public static void main(String[] a) throws Throwable {
        MethodHandles.Lookup l = MethodHandles.lookup();
        MethodHandle j = l.findStatic(Handles.class, "join", MethodType.methodType(String.class, String.class, Object.class));
        System.out.println((String) j.invokeExact("a", (Object) 3));
        System.out.println(j.invoke("b", 4));
        MethodHandle add = l.findVirtual(Handles.class, "add", MethodType.methodType(int.class, int.class, long.class));
        System.out.println((int) add.invokeExact(new Handles(), 1, 2L));
        System.out.println(add.bindTo(new Handles()).invoke((short) 10, 20));
        System.out.println(add.invokeWithArguments(new Handles(), 7, 8L));
        MethodHandle area = l.findVirtual(Shape.class, "area", MethodType.methodType(double.class, double.class));
        System.out.println((double) area.invoke(new Sq(), 1.5));
        System.out.println((int) l.findGetter(Handles.class, "x", int.class).invoke(new Handles()));
        l.findStaticSetter(Handles.class, "s", long.class).invoke(99L);
        System.out.println(s);
        System.out.println(((List<?>) l.findConstructor(ArrayList.class, MethodType.methodType(void.class, Collection.class)).invoke(Arrays.asList(1, 2))).size());
        MethodHandle g = MethodHandles.guardWithTest(l.findVirtual(String.class, "isEmpty", MethodType.methodType(boolean.class)), MethodHandles.dropArguments(MethodHandles.constant(String.class, "empty"), 0, String.class), MethodHandles.identity(String.class));
        System.out.println((String) g.invokeExact("") + (String) g.invokeExact("full"));
        System.out.println(MethodHandles.insertArguments(j, 1, 42).invoke("ins"));
        System.out.println(MethodHandles.filterReturnValue(j, l.findVirtual(String.class, "length", MethodType.methodType(int.class))).invoke("four", "x"));
        System.out.println(j.asSpreader(Object[].class, 2).invoke(new Object[]{"sp", 1}));
        System.out.println(((Object[]) MethodHandles.identity(Object[].class).asCollector(Object[].class, 3).invoke(1, 2, 3)).length);
        try { l.findStatic(Handles.class, "bang", MethodType.methodType(void.class, int.class)).invoke(3); } catch (IllegalStateException e) { System.out.println(e.getMessage() + " " + e.getStackTrace().length); }
        try { j.invokeExact("a", "b"); } catch (WrongMethodTypeException e) { System.out.println(e.getMessage()); }
        try { l.findStatic(Handles.class, "none", MethodType.methodType(void.class)); } catch (NoSuchMethodException e) { System.out.println(e); }
        MutableCallSite site = new MutableCallSite(MethodHandles.constant(int.class, 1));
        MethodHandle inv = site.dynamicInvoker();
        System.out.print((int) inv.invokeExact()); site.setTarget(MethodHandles.constant(int.class, 2)); System.out.println((int) inv.invokeExact());
        MethodHandle caught = MethodHandles.catchException(l.findStatic(Handles.class, "bang", MethodType.methodType(void.class, int.class)), IllegalStateException.class, MethodHandles.dropArguments(MethodHandles.constant(Object.class, null).asType(MethodType.methodType(void.class)), 0, IllegalStateException.class));
        caught.invoke(5);
        Shape p = MethodHandleProxies.asInterfaceInstance(Shape.class, l.findVirtual(Sq.class, "area", MethodType.methodType(double.class, double.class)).bindTo(new Sq()));
        System.out.println(p.area(4));
        System.out.println(l.revealDirect(j));
        long t = 0; for (int i = 0; i < 1000; ++i) t += (int) add.invokeExact(new Handles(), i, 1L);
        System.out.println(t);
        more(l);
    }
    static MethodType type(Class<?> r, Class<?>... p) { return MethodType.methodType(r, p); }
    static void more(MethodHandles.Lookup l) throws Throwable {
        System.out.println((String) l.findStatic(Handles.class, "none", type(String.class)).invokeExact());
        MethodHandle five = l.findStatic(Handles.class, "five", type(String.class, byte.class, long.class, char.class, double.class, String.class));
        System.out.println((String) five.invokeExact((byte) -3, 1L << 40, 'x', 0.1, "end"));
        System.out.println(MethodHandles.permuteArguments(five, type(String.class, String.class, double.class, char.class, long.class, byte.class), 4, 3, 2, 1, 0).invoke("other", 2.5, 'y', 7L, (byte) 9));
        MethodHandle twenty = l.findStatic(Handles.class, "twenty", type(String.class, int.class, long.class, double.class, int.class, long.class, double.class, int.class, long.class, double.class, int.class, long.class, double.class, int.class, long.class, double.class, int.class, long.class, double.class, int.class, String.class));
        System.out.println((String) twenty.invokeExact(1, 2L, 3.5, 4, 5L, 6.5, 7, 8L, 9.5, 10, 11L, 12.5, 13, 14L, 15.5, 16, 17L, 18.5, 19, "."));
        System.out.println(twenty.invokeWithArguments(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, "!"));
        System.out.println(l.findVirtual(Handles.class, "secret", type(String.class, String.class)).invoke(new Handles(), "s"));
        System.out.println(l.findSpecial(Handles.class, "secret", type(String.class, String.class), Handles.class).invoke(new Handles(), "t"));
        String above = (String) Polite.above().invoke(new Polite());
        System.out.println(above.startsWith("Handles$Polite@"));
        MethodHandle many = l.findStatic(Handles.class, "many", type(String.class, String.class, Object[].class));
        System.out.println(many.isVarargsCollector() + " " + many.invoke("v") + many.invoke("v", 1) + many.invoke("v", 1, "2", 3.0) + many.asFixedArity().invoke("f", new Object[]{4}));
        System.out.println((boolean) l.findStatic(Handles.class, "flag", type(boolean.class, byte.class, short.class, char.class, boolean.class)).invokeExact((byte) -1, (short) -2, '\uffff', true));
        System.out.println((byte) l.findStatic(Handles.class, "small", type(byte.class, int.class)).invokeExact(200));
        System.out.println((int) l.findVirtual(Handles.class, "locked", type(int.class, int.class)).invokeExact(new Handles(), 6));
        MethodHandle greet = l.findVirtual(Greets.class, "greet", type(String.class, String.class));
        System.out.println(greet.invoke(new Polite(), "a") + ", " + greet.invoke(new Plain(), "b"));
        MethodHandle plain = l.findVirtual(Plain.class, "greet", type(String.class, String.class));
        System.out.println(plain.invoke(new Plain(), "c") + " " + l.revealDirect(plain));
        MethodHandle half = l.findVirtual(Half.class, "area", type(double.class, double.class));
        System.out.println(half.invoke((Half) new Half() { public double area(double k) { return -k; } }, 3) + " " + l.revealDirect(half));
        System.out.println(l.findVirtual(Greets.class, "toString", type(String.class)).invoke(new Polite()) + " " + l.findVirtual(Object.class, "toString", type(String.class)).invoke(new Handles()));
        System.out.println(l.findVirtual(int[].class, "clone", type(Object.class)).type());
        System.out.println(l.unreflect(String.class.getMethod("concat", String.class)).invoke("un", "reflected") + " " + l.unreflectConstructor(String.class.getConstructor(char[].class)).invoke(new char[]{'c'}) + " " + l.unreflectGetter(Handles.class.getDeclaredField("s")).invoke());
        l.findSetter(Handles.class, "x", int.class).invoke(new Handles(), 4);
        MethodHandle put = MethodHandles.arrayElementSetter(long[].class), take = MethodHandles.arrayElementGetter(long[].class);
        long[] longs = new long[3];
        put.invokeExact(longs, 1, 77L);
        System.out.println((long) take.invokeExact(longs, 1));
        try { long v = (long) take.invokeExact(longs, 3); } catch (ArrayIndexOutOfBoundsException e) { System.out.println(e.getMessage()); }
        System.out.println(MethodHandles.foldArguments(many.asCollector(Object[].class, 2), MethodHandles.dropArguments(MethodHandles.constant(String.class, "fold"), 0, Object.class)).invoke((Object) "p", (Object) "q"));
        VolatileCallSite site = new VolatileCallSite(MethodHandles.constant(String.class, "first"));
        MethodHandle now = site.dynamicInvoker();
        System.out.print((String) now.invokeExact());
        site.setTarget(MethodHandles.constant(String.class, " second"));
        System.out.println((String) now.invokeExact());
        SwitchPoint sp = new SwitchPoint();
        MethodHandle sw = sp.guardWithTest(MethodHandles.constant(int.class, 1), MethodHandles.constant(int.class, 2));
        System.out.print((int) sw.invokeExact());
        SwitchPoint.invalidateAll(new SwitchPoint[]{sp});
        System.out.println((int) sw.invokeExact());
        fails("null receiver", () -> { greet.invoke((Polite) null, "x"); });
        fails("null handle", () -> { MethodHandle h = null; h.invokeExact(); });
        fails("wrong class", () -> { greet.invoke((Object) "text", "x"); });
        fails("wrong number", () -> { greet.invoke(new Plain()); });
        fails("abstract", () -> { l.findStatic(Greets.class, "greet", type(String.class, String.class)); });
        fails("static", () -> { l.findVirtual(Handles.class, "none", type(String.class)); });
        fails("field", () -> { l.findGetter(Handles.class, "nothing", int.class); });
        fails("field's kind", () -> { l.findStaticGetter(Handles.class, "x", int.class); });
        fails("private", () -> { MethodHandles.publicLookup().findVirtual(Handles.class, "secret", type(String.class, String.class)); });
        fails("private field", () -> { MethodHandles.publicLookup().findGetter(Handles.class, "x", int.class); });
        fails("not public", () -> { MethodHandles.publicLookup().findStatic(Handles.class, "none", type(String.class)); });
        fails("protected", () -> { l.findVirtual(Object.class, "clone", type(Object.class)); });
        System.out.println(l.findVirtual(Handles.class, "clone", type(Object.class)).type());
        fails("another's", () -> { l.findSpecial(Object.class, "toString", type(String.class), String.class); });
        fails("reflection", () -> { MethodHandle.class.getMethod("invokeExact", Object[].class).invoke(five, (Object) new Object[0]); });
        fails("unboxing", () -> { int v = (int) (Integer) five.asType(type(Integer.class, byte.class, long.class, char.class, double.class, String.class)).invoke((byte) 1, 2L, 'c', 4.0, "e"); });
        System.out.println(((String) MethodHandles.exactInvoker(five.type()).invokeExact(five, (byte) 1, 2L, '3', 4.0, "5")) + " " + MethodHandles.invoker(five.type()).invoke(five, (byte) 6, 7L, '8', 9.0, "10"));
        System.out.println(l.findStatic(Class.class, "forName", type(Class.class, String.class)).invoke("Handles$Polite"));
        inside();
        self = l.findStatic(Handles.class, "deep", type(void.class, long.class, Object.class));
        try { deep(0, "x"); } catch (StackOverflowError e) { System.out.println(depth > 100); }
        String all = "";
        for (int i = 0; i < 40; ++i) { MethodHandle h = MethodHandles.insertArguments(five, 1, (long) i, 'z'); all += h.invoke((byte) i, i / 2.0, "").toString().length(); }
        System.out.println(all);
    }
    /** What only the library itself asks of the VM. */
    static void inside() throws Exception {
        Class<?> member = Class.forName("java.lang.invoke.MemberName"), natives = Class.forName("java.lang.invoke.MethodHandleNatives");
        java.lang.reflect.Method info = natives.getDeclaredMethod("getMemberVMInfo", member);
        info.setAccessible(true);
        for (java.lang.reflect.AccessibleObject from : new java.lang.reflect.AccessibleObject[]{Handles.class.getDeclaredField("x"), Handles.class.getDeclaredField("s"), Handles.class.getDeclaredMethod("five", byte.class, long.class, char.class, double.class, String.class), Handles.class.getDeclaredMethod("toString"), Handles.class.getDeclaredConstructor()}) {
            java.lang.reflect.Constructor<?> make = member.getConstructor(from.getClass());
            make.setAccessible(true);
            Object m = make.newInstance(from);
            for (String f : new String[]{"name", "type"}) { java.lang.reflect.Field field = member.getDeclaredField(f); field.setAccessible(true); field.set(m, null); }
            for (String f : new String[]{"getName", from instanceof java.lang.reflect.Field ? "getFieldType" : "getMethodType", "getDeclaringClass"}) { java.lang.reflect.Method get = member.getMethod(f); get.setAccessible(true); System.out.print(get.invoke(m) + " "); }
            Object[] two = (Object[]) info.invoke(null, m);
            System.out.println(((Long) two[0] >= 0) + " " + (two[1] == m ? "itself" : two[1]));
        }
    }
    interface Body { void run() throws Throwable; }
    static void fails(String what, Body b) {
        try { b.run(); System.out.println(what + ": nothing thrown"); }
        catch (java.lang.reflect.InvocationTargetException e) { System.out.println(what + ": " + e + " because of " + e.getCause()); }
        catch (Throwable e) { System.out.println(what + ": " + e); }
    }
}
