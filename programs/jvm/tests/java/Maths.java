import java.util.Random;

/** Every function of StrictMath: a sum of the results' bits, with all NaNs counted as the same. */
public class Maths {
    interface One { double of(double x); }
    interface Two { double of(double x, double y); }
    static final double[] SPECIAL = {0, -0.0, 1, -1, 0.5, -0.5, 2, -2, 10, 100, Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, Double.MIN_VALUE, -Double.MIN_VALUE, Double.MAX_VALUE, -Double.MAX_VALUE,
        Double.MIN_NORMAL, 1e-300, 1e300, -1e300, 1e22, 709.78, 710, -745.1, -745.2, 0.4375, 0.6875, 1.1875, 2.4375, 0.34657, 1.0397, 22, 0x1p-28, 0x1p-54, 0x1p52, 0x1p53, 1 - 0x1p-53, 1 + 0x1p-52, 1.0 / 3, 3, 4.5, -3, 1e15, -7.5e15};
    static final int COUNT = 300;
    static double[] numbers(int seed) {
        double[] a = new double[SPECIAL.length + 80 + 3 * COUNT];
        int n = 0;
        for (double d : SPECIAL) a[n++] = d;
        for (int i = -40; i < 40; ++i) a[n++] = i * (Math.PI / 2) * (i % 3 == 0 ? 1e9 : 1);
        Random r = new Random(seed);
        for (int i = 0; i < COUNT; ++i) { a[n++] = Double.longBitsToDouble(r.nextLong()); a[n++] = (r.nextDouble() - 0.5) * 50; a[n++] = r.nextDouble() * 2 - 1; }
        return a;
    }
    static long add(long sum, double d) { return sum * 31 + (d != d ? 0x7ff8000000000000L : Double.doubleToRawLongBits(d)); }
    static void one(String name, One f) {
        long sum = 0;
        for (double x : numbers(1)) sum = add(sum, f.of(x));
        System.out.println(name + " " + Long.toHexString(sum) + " " + f.of(0.7));
    }
    static void two(String name, Two f) {
        long sum = 0;
        for (double x : SPECIAL) for (double y : SPECIAL) sum = add(sum, f.of(x, y));
        double[] a = numbers(2), b = numbers(3);
        for (int i = 0; i < a.length; ++i) sum = add(add(sum, f.of(a[i], b[i])), f.of(Math.abs(a[i]), b[a.length - 1 - i]));
        System.out.println(name + " " + Long.toHexString(sum) + " " + f.of(0.7, 2.5));
    }
    public static void main(String[] args) {
        one("sin", new One() { public double of(double x) { return StrictMath.sin(x); } });
        one("cos", new One() { public double of(double x) { return StrictMath.cos(x); } });
        one("tan", new One() { public double of(double x) { return StrictMath.tan(x); } });
        one("asin", new One() { public double of(double x) { return StrictMath.asin(x); } });
        one("acos", new One() { public double of(double x) { return StrictMath.acos(x); } });
        one("atan", new One() { public double of(double x) { return StrictMath.atan(x); } });
        one("exp", new One() { public double of(double x) { return StrictMath.exp(x); } });
        one("expm1", new One() { public double of(double x) { return StrictMath.expm1(x); } });
        one("log", new One() { public double of(double x) { return StrictMath.log(x); } });
        one("log10", new One() { public double of(double x) { return StrictMath.log10(x); } });
        one("log1p", new One() { public double of(double x) { return StrictMath.log1p(x); } });
        one("sqrt", new One() { public double of(double x) { return StrictMath.sqrt(x); } });
        one("cbrt", new One() { public double of(double x) { return StrictMath.cbrt(x); } });
        one("sinh", new One() { public double of(double x) { return StrictMath.sinh(x); } });
        one("cosh", new One() { public double of(double x) { return StrictMath.cosh(x); } });
        one("tanh", new One() { public double of(double x) { return StrictMath.tanh(x); } });
        one("floor", new One() { public double of(double x) { return Math.floor(x) + Math.ceil(x) + Math.rint(x); } });
        one("scalb", new One() { public double of(double x) { return Math.scalb(x, (int) (x * 7)) + Math.ulp(x); } });
        two("pow", new Two() { public double of(double x, double y) { return StrictMath.pow(x, y); } });
        two("atan2", new Two() { public double of(double x, double y) { return StrictMath.atan2(x, y); } });
        two("hypot", new Two() { public double of(double x, double y) { return StrictMath.hypot(x, y); } });
        two("remainder", new Two() { public double of(double x, double y) { return StrictMath.IEEEremainder(x, y); } });
        two("%", new Two() { public double of(double x, double y) { return x % y; } });
        System.out.println((Math.abs(Math.sin(1) - StrictMath.sin(1)) < 1e-15) + " " + (Math.abs(Math.pow(2, 0.5) - Math.sqrt(2)) < 1e-15) + " " + Math.round(2.5) + " " + Math.toDegrees(Math.PI) + " " + Math.toIntExact(5));
    }
}
