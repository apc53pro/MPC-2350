public class Init {
    static int say(String s) { T.s(s); return 1; }
    static class Parent { static { say("Parent"); } static int p = say("Parent.p"); static final int CONST = 5; static final String TEXT = "text"; static final Integer BOXED = new Integer(say("boxed")); }
    static class Child extends Parent { static { say("Child"); } static int c = 9; static void m() { say("Child.m"); } }
    interface I { int X = say("I.X"); }
    interface D { int Y = say("D.Y"); default void d() { } }
    static class Impl implements I, D { static { say("Impl"); } }
    static class Ring1 { static { say("Ring1"); } static int a = 1 + Ring2.b; }
    static class Ring2 { static { say("Ring2"); } static int b = 10 + Ring1.a; }
    static class Fails { static { say("Fails"); if (true) throw new IllegalArgumentException("no"); } static int v; }
    static class FailsError { static { say("FailsError"); if (true) throw new NoSuchFieldError("error"); } static int v; }
    static class Heir extends Fails { static { say("Heir"); } static int w; }
    public static void main(String[] args) {
        T.i(Child.CONST); T.s(Parent.TEXT); Child[] none = new Child[3]; T.i(none.length); T.s("before"); T.i(Child.p); T.s("parent only"); T.i(Child.c); Child.m();
        new Impl(); T.s("made"); T.i(Impl.X); T.i(Ring1.a); T.i(Ring2.b);
        for (int k = 0; k < 2; ++k) try { T.i(Fails.v); } catch (Throwable t) { T.s(t.getClass().getName()); T.s(t.getMessage()); T.s(t.getCause() == null ? "no cause" : t.getCause().toString()); }
        for (int k = 0; k < 2; ++k) try { T.i(FailsError.v); } catch (Throwable t) { T.s(t.toString()); }
        for (int k = 0; k < 2; ++k) try { new Heir(); } catch (Throwable t) { T.s(t.toString()); }
        Object late = null; try { Class.forName("Init$Fails"); } catch (Throwable t) { T.s(t.toString()); }
    }
}
