public class Arrays2 {
    static void copy(Object a, int i, Object b, int j, int n) { try { System.arraycopy(a, i, b, j, n); T.s("copied"); } catch (IndexOutOfBoundsException e) { T.s("bounds"); } catch (ArrayStoreException e) { T.s("store"); } catch (NullPointerException e) { T.s("null"); } }
    static void show(int[] a) { for (int v : a) T.i(v); }
    public static void main(String[] args) {
        boolean[] z = new boolean[3]; byte[] b = new byte[3]; char[] c = new char[3]; short[] s = new short[3]; int[] i = new int[3]; long[] l = new long[3]; float[] f = new float[3]; double[] d = new double[3]; Object[] o = new Object[3];
        for (int k = 0; k < 3; ++k) { T.i(z[k] ? 1 : 0); T.i(b[k]); T.i(c[k]); T.i(s[k]); T.i(i[k]); T.l(l[k]); T.f(f[k]); T.d(d[k]); T.i(o[k] == null ? 1 : 0); }
        for (int k = 0; k < 3; ++k) { z[k] = k != 1; b[k] = (byte) (k + 127); c[k] = (char) (k - 1); s[k] = (short) (k + 32767); i[k] = -k; l[k] = (1L << 40) + k; f[k] = k / 2f; d[k] = -k / 4d; o[k] = k == 1 ? "one" : null; }
        for (int k = 0; k < 3; ++k) { T.i(z[k] ? 1 : 0); T.i(b[k]); T.i(c[k]); T.i(s[k]); T.i(i[k]); T.l(l[k]); T.f(f[k]); T.d(d[k]); T.i(o[k] == null ? 1 : 0); }
        T.i(z.length + b.length + c.length + s.length + i.length + l.length + f.length + d.length + o.length); T.i(new int[0].length);
        int[][][] full = new int[2][3][4]; full[1][2][3] = 5; T.i(full[1][2][3] + full[0][0].length + full[1].length + full.length);
        long[][][] part = new long[2][3][]; T.i(part[1][2] == null ? 1 : 0); part[0][1] = new long[]{1, 2}; T.l(part[0][1][1]);
        String[][] texts = {{"a", "b"}, {}, {"c"}}; T.i(texts.length + texts[0].length + texts[1].length); T.s(texts[2][0]);
        int[][] empty = new int[0][5]; T.i(empty.length);
        int[] a = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}; copy(a, 0, a, 3, 6); show(a); copy(a, 3, a, 0, 6); show(a); copy(a, 5, a, 5, 5); copy(a, 5, a, 6, 5); copy(a, -1, a, 0, 1); copy(a, 0, a, 0, -1); copy(a, 10, a, 10, 0); copy(a, 11, a, 0, 0); copy(a, 0, a, Integer.MAX_VALUE, 5);
        copy(a, 0, l, 0, 1); copy(null, 0, a, 0, 1); copy("text", 0, a, 0, 1);
        Object[] mixed = {"x", "y", new Integer(5), "z"}; String[] strings = new String[4]; copy(mixed, 0, strings, 0, 4); T.s(strings[0]); T.s(strings[1]); T.s(strings[2]); T.s(strings[3]);
        long[] big = new long[2000]; for (int k = 0; k < big.length; ++k) big[k] = k * 3L; copy(big, 0, big, 1, 1999); long sum = 0; for (long v : big) sum += v; T.l(sum);
        byte[] bytes = new byte[9000]; for (int k = 0; k < bytes.length; ++k) bytes[k] = (byte) k; copy(bytes, 0, bytes, 4099, 4900); int check = 0; for (byte v : bytes) check = check * 31 + v; T.i(check);
        int[] huge = new int[3000000]; huge[0] = 1; huge[2999999] = 2; T.i(huge[0] + huge[2999999] + huge[1500000] + huge.length);
        Object[] refs = new Object[5000]; for (int k = 0; k < refs.length; ++k) refs[k] = new int[]{k}; int total = 0; for (Object r : refs) total += ((int[]) r)[0]; T.i(total);
    }
}
