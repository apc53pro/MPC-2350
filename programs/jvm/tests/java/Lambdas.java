import java.io.*;
import java.util.*;
import java.util.concurrent.Callable;
import java.util.function.*;

/** Lambdas and method references of every kind. */
public class Lambdas {
    interface Ints { int of(int a); }
    interface Longs { long of(int a, long b); }
    interface Any<T, R> { R of(T t); }
    interface Text extends Any<String, String> { String of(String s); }           // needs a bridge
    interface Greeting { String name(); default String greet() { return "hello " + name(); } static Greeting to(String s) { return () -> s; } }
    interface Many { String all(boolean z, byte b, char c, short s, int i, long j, float f, double d, Object o); }
    interface Wide { double of(int i); }
    interface Boxer { Object of(int i); }
    interface Unboxer { long of(Integer i); }
    interface Nothing { void of(String s); }
    interface Make { List<String> of(int n); }
    interface Arrays2 { int[] of(int n); }
    static final Supplier<String> FROM_STATIC = () -> "static " + Lambdas.class.getSimpleName();
    static int count;
    final int field;
    Lambdas(int field) { this.field = field; }
    Lambdas() { this(-1); }
    int plus(int x) { return field + x; }
    private String mine(String s) { return field + s; }
    static int twice(int x) { return 2 * x; }
    static long sum(long a, long b) { return a + b; }
    static int add(String s) { count += s.length(); return count; }
    static int sumAll(int... all) { int n = 0; for (int i : all) n += i; return n; }
    IntSupplier later() { return () -> field * 10; }
    Ints ref() { return this::plus; }
    Function<String, String> own() { return this::mine; }
    static class Child extends Lambdas { Child() { super(7); } @Override int plus(int x) { return -x; } Ints above() { return super::plus; } }

    static Runnable runner(int n) { return () -> { ++count; if (n > 0) runner(n - 1).run(); }; }
    static Supplier<Object> same() { return () -> 1; }
    static <T extends Number & Comparable<T>> int compare(T a, T b) { Comparator<T> c = T::compareTo; return c.compare(a, b); }

    static void basic() {
        System.out.println((same() == same()) + " " + same().get() + " " + FROM_STATIC.get() + " " + same().getClass().isSynthetic() + " " + same().getClass().getInterfaces()[0].getName());
        boolean z = true; byte b = -3; char c = 'x'; short s = 400; int i = 70000; long j = 1L << 40; float f = 1.5f; double d = Math.PI; Object o = "o"; int[] array = {1, 2};
        Supplier<String> all = () -> z + " " + b + c + s + " " + i + " " + j + " " + f + " " + d + o + array.length;
        System.out.println(all.get());
        Many m = (z2, b2, c2, s2, i2, j2, f2, d2, o2) -> "" + z2 + b2 + c2 + s2 + i2 + j2 + f2 + d2 + o2 + i;
        System.out.println(m.all(false, (byte) 1, 'y', (short) 2, 3, 4, 5, 6, null));
        Lambdas l = new Lambdas(4);
        System.out.println(l.later().getAsInt() + " " + l.ref().of(5) + " " + l.own().apply("!") + " " + new Child().ref().of(5) + " " + new Child().above().of(5));
    }
    static void references() {
        Ints a = Lambdas::twice, b = new Lambdas(1)::plus;
        ToIntBiFunction<Lambdas, Integer> c = Lambdas::plus;
        Function<Integer, Lambdas> d = Lambdas::new;
        Supplier<Lambdas> e = Lambdas::new;
        Make f = ArrayList::new;
        Arrays2 g = int[]::new;
        IntFunction<String[][]> h = String[][]::new;
        System.out.println(a.of(4) + " " + b.of(4) + " " + c.applyAsInt(new Lambdas(10), 5) + " " + d.apply(9).field + " " + e.get().field + " " + f.of(3) + " " + g.of(3).length + " " + h.apply(2).length);
        Function<Object, String> to = Object::toString;
        Function<CharSequence, Integer> length = CharSequence::length;
        BiFunction<String, String, Boolean> equal = String::equalsIgnoreCase;
        BiPredicate<List<String>, String> has = List::contains;
        System.out.println(to.apply(5) + " " + length.apply("four") + " " + equal.apply("a", "A") + " " + has.test(Arrays.asList("x"), "x") + " " + compare(3, 4));
        int[] data = {3, 1};
        Supplier<Object> copy = data::clone;
        System.out.println(((int[]) copy.get()).length);
        try { String no = null; Supplier<Integer> s = no::length; } catch (NullPointerException x) { System.out.println("null receiver"); }
    }
    static void conversions() throws Exception {
        Wide w = Lambdas::twice; Boxer x = Lambdas::twice; Unboxer u = Lambdas::twice; Longs l = Lambdas::sum;
        System.out.println(w.of(3) + " " + x.of(3).getClass() + " " + u.of(8) + " " + l.of(2, 3));
        Nothing n = Lambdas::add; n.of("abc"); n.of("de");
        System.out.println(count);
        Function<Integer, Long> widened = (Integer i) -> (long) i; ToDoubleFunction<Integer> td = Integer::intValue; Function<Integer, Object> any = Lambdas::twice; Supplier<Long> big = () -> 5L; BooleanSupplier yes = Boolean.TRUE::booleanValue;
        System.out.println(widened.apply(4) + " " + td.applyAsDouble(6) + " " + any.apply(21) + " " + big.get() + " " + yes.getAsBoolean());
        IntBinaryOperator max = Math::max; IntUnaryOperator chars = c -> (char) c; ToLongFunction<Character> code = Character::charValue; IntFunction<Character> digit = i -> Character.forDigit(i, 10);
        System.out.println(max.applyAsInt(4, 9) + " " + chars.applyAsInt(65601) + " " + code.applyAsLong('A') + " " + digit.apply(7));
        Function<int[], Integer> sum = Lambdas::sumAll; Callable<Void> none = () -> null;
        System.out.println(sum.apply(new int[] {1, 2, 3}) + " " + none.call());
        Text t = s -> s + "!"; Any<String, String> bridged = t;
        System.out.println(t.of("a") + bridged.of("b"));
        try { @SuppressWarnings({"unchecked", "rawtypes"}) Object bad = ((Any) t).of(5); } catch (ClassCastException e) { System.out.println(e.getMessage()); }
        try { Function<Integer, Integer> f = i -> i + 1; Integer no = null; f.apply(no); } catch (NullPointerException e) { System.out.println("null to int"); }
    }
    static void interfaces() throws Exception {
        System.out.println(Greeting.to("you").greet());
        Runnable r = (Runnable & Serializable & Cloneable) () -> System.out.println("ran");
        r.run();
        System.out.println((r instanceof Serializable) + " " + (r instanceof Cloneable));
        String word = "kept"; long number = 12;
        Supplier<String> s = (Supplier<String> & Serializable) () -> word + number;
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        new ObjectOutputStream(o).writeObject(s);
        Object back = new ObjectInputStream(new ByteArrayInputStream(o.toByteArray())).readObject();
        System.out.println(((Supplier<?>) back).get() + " " + (back == s));
    }
    static void failing(Runnable r) {
        try { r.run(); } catch (RuntimeException e) {
            StringBuilder b = new StringBuilder(e.getMessage());
            for (StackTraceElement x : e.getStackTrace()) b.append(' ').append(x.getMethodName()).append(x.getClassName().contains("$$Lambda$") ? "*" : ":" + x.getLineNumber());
            System.out.println(b);
        }
    }
    static void many() throws Exception {
        count = 0;
        runner(50).run();
        System.out.println(count);
        long sum = 0;
        for (int i = 0; i < 1000; ++i) { int k = i; IntSupplier s = () -> k * 2; sum += s.getAsInt(); }
        System.out.println(sum);
        failing(() -> { throw new IllegalStateException("thrown"); });
        failing(() -> { Object o = "s"; Integer i = (Integer) o; });
        Thread[] all = new Thread[4];
        int[] seen = new int[4];
        for (int i = 0; i < 4; ++i) { int k = i; all[i] = new Thread(() -> seen[k] = k + 1); all[i].start(); }
        for (Thread t : all) t.join();
        System.out.println(Arrays.toString(seen));
    }
    public static void main(String[] args) throws Exception { basic(); references(); conversions(); interfaces(); many(); }
}
