/** Which default method runs: the most specific one, whatever the order of the interfaces. */
public class Defaults {
    interface A { default String m() { return "A"; } }
    interface B { default String m() { return "B"; } }
    interface C { String m(); }
    interface D extends A, B { default String m() { return "D" + A.super.m() + B.super.m(); } }
    interface E extends D { }
    interface F extends A, C { default String m() { return "F"; } }
    interface G extends D, C { default String m() { return "G"; } }
    static class X implements A, B, D { }
    static class Y implements B, E, A { }
    static class Z extends X implements C, G { }
    static class W implements C, F, A { }
    static class V extends X implements A { }
    public static void main(String[] args) {
        A[] all = {new X(), new Y(), new Z(), new W(), new V()};
        for (A a : all) System.out.println(a.m());
        System.out.println(new X().m() + new Y().m() + new Z().m() + new W().m() + ((B) new Z()).m() + ((C) new Z()).m() + ((D) new V()).m());
    }
}
