public class Numbers {
    static final int[] I = {0, 1, -1, 2, 31, 32, 63, 64, 12345678, -98765, Integer.MIN_VALUE, Integer.MAX_VALUE};
    static final long[] L = {0, 1, -1, 2, 31, 32, 63, 64, 1234567890123L, -98765432109L, Long.MIN_VALUE, Long.MAX_VALUE, 0xffffffffL, 1L << 53, (1L << 53) + 1};
    static final float[] F = {0f, -0f, 1f, -1f, 2f, 31f, 0.1f, 64f, 3.7f, -3.7f, 1e10f, 3e9f, 1e20f, Float.MIN_VALUE, Float.MAX_VALUE, -Float.MAX_VALUE,
        Float.NaN, Float.POSITIVE_INFINITY, Float.NEGATIVE_INFINITY, Float.MIN_NORMAL, 16777217f};
    static final double[] D = {0d, -0d, 1d, -1d, 2d, 31d, 0.1d, 64d, 3.7d, -3.7d, 1e10, 3e9, 1e20, 1e300, Double.MIN_VALUE, Double.MAX_VALUE, -Double.MAX_VALUE,
        Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, Double.MIN_NORMAL, 1e-40, 0.1f, 9.007199254740993e15, 1.0000000596046448};

    static void ints(int a, int b) {
        T.i(a + b); T.i(a - b); T.i(a * b); T.i(a & b); T.i(a | b); T.i(a ^ b); T.i(a << b); T.i(a >> b); T.i(a >>> b);
        if (b != 0) { T.i(a / b); T.i(a % b); }
        T.i((a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (a == b ? 16 : 0) + (a != b ? 32 : 0));
    }
    static void longs(long a, long b) {
        T.l(a + b); T.l(a - b); T.l(a * b); T.l(a & b); T.l(a | b); T.l(a ^ b); T.l(a << (int) b); T.l(a >> (int) b); T.l(a >>> (int) b);
        if (b != 0) { T.l(a / b); T.l(a % b); }
        T.i((a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (a == b ? 16 : 0) + (a != b ? 32 : 0));
    }
    static void floats(float a, float b) {
        T.f(a + b); T.f(a - b); T.f(a * b); T.f(a / b); T.f(a % b);
        T.i((a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (a == b ? 16 : 0) + (a != b ? 32 : 0));
    }
    static void doubles(double a, double b) {
        T.d(a + b); T.d(a - b); T.d(a * b); T.d(a / b); T.d(a % b);
        T.i((a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (a == b ? 16 : 0) + (a != b ? 32 : 0));
    }
    public static void main(String[] args) {
        for (int a : I) { T.i(-a); T.l(a); T.f(a); T.d(a); T.i((byte) a); T.i((char) a); T.i((short) a); for (int b : I) ints(a, b); }
        for (long a : L) { T.l(-a); T.i((int) a); T.f(a); T.d(a); for (long b : L) longs(a, b); }
        for (float a : F) { T.f(-a); T.i((int) a); T.l((long) a); T.d(a); for (float b : F) floats(a, b); }
        for (double a : D) { T.d(-a); T.i((int) a); T.l((long) a); T.f((float) a); for (double b : D) doubles(a, b); }
        long seed = 42;     // rounding of ordinary values
        for (int n = 0; n < 300; ++n) {
            seed = seed * 0x5DEECE66DL + 11;
            double a = Double.longBitsToDouble((seed & 0x000fffffffffffffL) | (long) (1023 + (seed >>> 58)) << 52);
            seed = seed * 0x5DEECE66DL + 11;
            double b = Double.longBitsToDouble((seed & 0x000fffffffffffffL) | (long) (1023 - (seed >>> 58)) << 52);
            doubles(a, b); T.f((float) a); T.d(seed); T.f(seed); T.l((long) (a * 1e9)); floats((float) a, (float) b);
        }
    }
}
