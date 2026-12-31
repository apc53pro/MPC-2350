// smaller: less
public class Garbage {
    static class Node { Node left, right; int value; byte[] load; Node(int v) { value = v; } }
    static Node build(int depth, int v) { Node n = new Node(v); if (depth > 0) { n.left = build(depth - 1, 2 * v); n.right = build(depth - 1, 2 * v + 1); } else if (v % 8 == 0) n.load = new byte[v % 100]; return n; }
    static long sum(Node n) { return n == null ? 0 : n.value + (n.load == null ? 0 : n.load.length) + sum(n.left) + sum(n.right); }
    static class Pair { Object a, b; }
    static Object make(int n) { Object o = null; for (int i = 0; i < n; ++i) { Pair p = new Pair(); p.a = o; o = i % 50 == 0 ? null : p; } return o; }
    static int depth(Object o) { int n = 0; while (o != null) { ++n; o = ((Pair) o).a; } return n; }
    static int during(int n) { Object held = new int[]{n}; try { make(300); if (n % 2 == 0) throw new RuntimeException(); return ((int[]) held)[0]; } catch (RuntimeException e) { make(200); return -((int[]) held)[0]; } finally { make(100); T.i(((int[]) held)[0]); } }
    static int three(Object a, Object b, Object c) { return ((int[]) a)[0] * 100 + depth(b) + ((int[]) c)[0]; }
    static Object keeper; static Object[] table = new Object[3000]; static final int SCALE = Integer.parseInt("1");
    public static void main(String[] args) {
        boolean less = args.length > 0; Node tree = build(less ? 13 : 16, 1); T.l(sum(tree)); tree.right = null; T.l(sum(tree)); make(20000); T.l(sum(tree));
        long total = 0; String s = ""; for (int i = 0; i < (less ? 5000 : 60000); ++i) { s = new StringBuilder("n").append((char) ('a' + i % 26)).append(s.length() % 7).toString(); total += s.length() + s.charAt(1); } T.l(total);
        Object[] objects = new Object[500]; int[] hashes = new int[500];
        for (int i = 0; i < 500; ++i) { objects[i] = new Object(); hashes[i] = objects[i].hashCode(); make(20); }
        int same = 0; for (int i = 0; i < 500; ++i) if (objects[i].hashCode() == hashes[i]) ++same; T.i(same);
        for (int i = 0; i < table.length; ++i) { table[i] = new Pair(); ((Pair) table[i]).a = i > 0 ? table[i - 1] : null; ((Pair) table[(i * 7) % (i + 1)]).b = new int[]{i}; if (i % 100 == 0) make(200); }
        int found = 0; long content = 0; for (Object o : table) { Object b = ((Pair) o).b; if (b != null) { ++found; content += ((int[]) b)[0]; } } T.i(found); T.l(content); T.i(depth(table[2999]));
        Pair x = new Pair(), y = new Pair(); x.a = y; y.a = x; x.b = y; keeper = x; x = y = null; make(5000); Pair k = (Pair) keeper; T.i(((Pair) k.a).a == k ? 1 : 0); keeper = null; k = null; make(5000);
        for (int i = 1; i < 6; ++i) T.i(during(i));
        T.i(three(new int[]{1}, make(7), new int[]{5 + depth(make(90))}));
        long[][] rows = new long[40][]; for (int i = 0; i < 40; ++i) { rows[i] = new long[400 + i]; rows[i][i] = i; } long r = 0; for (int i = 0; i < 40; ++i) r += rows[i][i] + rows[i].length; T.l(r);
        Object[][] nested = new Object[30][30]; for (int i = 0; i < 30; ++i) for (int j = 0; j < 30; ++j) nested[i][j] = new int[]{i * j}; make(4000); long q = 0; for (Object[] n : nested) for (Object o : n) q += ((int[]) o)[0]; T.l(q);
    }
}
