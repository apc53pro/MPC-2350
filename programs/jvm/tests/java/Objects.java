public class Objects {
    interface Shape { int SIDES = 4; }
    interface Round extends Shape { }
    static class A { boolean z = true; byte b = -3; char c = 'x'; short s = -300; int i = 7; long l = 1L << 40; float f = 1.25f; double d = -0.5; Object o = "A"; int hidden = 1; private int own = 11; int own() { return own; } }
    static class B extends A implements Shape { byte b2 = 5; long l2 = -9; String text = "B"; int hidden = 2; private int own = 22; int ownB() { return own; } }
    static class C extends B implements Round, Cloneable { short last = 9; byte tail = 1; double end = 3.5; Object o2 = this; }
    static class Node { Node next; int value; Node(int v, Node n) { value = v; next = n; } }

    static int kind(Object o) {
        return (o instanceof A ? 1 : 0) | (o instanceof B ? 2 : 0) | (o instanceof Shape ? 4 : 0) | (o instanceof Round ? 8 : 0) | (o instanceof Cloneable ? 16 : 0)
            | (o instanceof int[] ? 32 : 0) | (o instanceof Object[] ? 64 : 0) | (o instanceof A[] ? 128 : 0) | (o instanceof Shape[] ? 256 : 0) | (o instanceof int[][] ? 512 : 0)
            | (o instanceof Object ? 1024 : 0) | (o instanceof java.io.Serializable ? 2048 : 0) | (o instanceof Object[][] ? 4096 : 0) | (o instanceof String ? 8192 : 0) | (o instanceof byte[] ? 16384 : 0);
    }
    static void show(A a) { T.i(a.z ? 1 : 0); T.i(a.b); T.i(a.c); T.i(a.s); T.i(a.i); T.l(a.l); T.f(a.f); T.d(a.d); T.s((String) a.o); T.i(a.hidden); }
    public static void main(String[] args) {
        C c = new C(); show(c); show(new A());
        c.z = false; c.b = (byte) 130; c.c = '\uffff'; c.s = (short) 70000; c.i = Integer.MIN_VALUE; c.l = Long.MIN_VALUE; c.f = -0f; c.d = 1e100; c.o = "changed";
        show(c);
        T.i(c.b2); T.l(c.l2); T.s(c.text); T.i(((B) c).hidden); T.i(((A) c).hidden); T.i(c.own()); T.i(c.ownB()); T.i(c.last); T.i(c.tail); T.d(c.end); T.i(c.o2 == c ? 1 : 0);
        Object[] all = {null, new Object(), new A(), new B(), c, new int[1], new Object[1], new A[1], new C[1], new int[2][2], new String[1][1], "s", new byte[0], new Round[0], new long[3]};
        for (Object o : all) T.i(kind(o));
        Object o = new C[2]; Shape[] shapes = (Shape[]) o; Round[] rounds = (Round[]) o; Object[] objects = (Object[]) (Object) shapes; T.i(objects.length + rounds.length);
        Cloneable k = (Cloneable) (Object) new int[2]; T.i(kind(k)); T.i(kind((Object) null)); A none = (A) (Object) null; T.i(none == null ? 1 : 0);
        Node list = null; for (int i = 0; i < 1000; ++i) list = new Node(i, list);
        int sum = 0; for (Node n = list; n != null; n = n.next) sum += n.value; T.i(sum); T.i(Shape.SIDES);
        long total = 0; int x = 3; total += x++; total += ++x; c.i = 10; c.i += 5; total += c.i--; total += c.i; c.l = 1; c.l <<= 33; total += c.l; T.l(total);
    }
}
