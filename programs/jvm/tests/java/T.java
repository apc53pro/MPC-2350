/** Output of the early tests. With -Xtest the VM replaces these methods, so that no library startup is needed. */
public class T {
    static void i(int v) { System.out.println(v); }
    static void l(long v) { System.out.println(v); }
    static void f(float v) { System.out.println(Integer.toHexString(Float.floatToIntBits(v))); }
    static void d(double v) { System.out.println(Long.toHexString(Double.doubleToLongBits(v))); }
    static void s(String v) { System.out.println(v); }
}
