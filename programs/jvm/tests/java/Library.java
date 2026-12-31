import java.lang.ref.*;
import java.math.*;
import java.util.*;
import java.util.regex.*;
public class Library {
    static class Ended { static int count; protected void finalize() { ++count; synchronized (Library.class) { Library.class.notifyAll(); } } }
    static void drop(int n) { for (int i = 0; i < n; ++i) new Ended(); }
    static int use(int n) { int[] a = new int[50]; for (int i = 0; i < 50; ++i) a[i] = n; return n == 0 ? 0 : a[3] - n + use(n - 1); }
    static class Kept implements java.io.Serializable { int n; double[] d = {0.1, -2e300}; float[] f = {1.5f, Float.NaN}; long l = -5; transient int gone = 3; static int made = 4; Kept(int v) { n = v; } public String toString() { return n + Arrays.toString(d) + Arrays.toString(f) + l + gone + made; } }
    enum Day { MON, TUE, WED }
    public static void main(String[] args) throws Exception {
        System.out.println(new StringBuilder().append(1).append('c').append(2L).append(1.5f).append(2.25).append(true).append((Object) null).append("s").append(new char[]{'x', 'y'}).insert(0, "<").reverse());
        System.out.println(String.format("%d %5.2f %s %x %08d %-6s| %,d %e %c %b %%", 42, 3.14159, "str", 255, 1234, "ab", 1234567, 12345.678, 'z', true));
        System.out.printf("%s %S %h %10.3e %+d %o%n", Arrays.asList(1, 2), "up", "hash", 0.00012345, 7, 8);
        Map<String, Integer> map = new HashMap<String, Integer>(); for (int i = 0; i < 200; ++i) map.put("key" + i, i * i); map.remove("key7"); int s = 0; for (int v : map.values()) s += v; System.out.println(map.size() + " " + s + " " + map.get("key12") + " " + map.containsKey("key7") + " " + map);
        Map<String, Integer> tree = new TreeMap<String, Integer>(map); System.out.println(((TreeMap<String, Integer>) tree).firstKey() + " " + ((TreeMap<String, Integer>) tree).headMap("key11"));
        List<Integer> list = new ArrayList<Integer>(); Random r = new Random(42); for (int i = 0; i < 100; ++i) list.add(r.nextInt(1000)); Collections.sort(list); System.out.println(list); Collections.shuffle(list, new Random(7)); System.out.println(list); Collections.sort(list, Collections.reverseOrder()); System.out.println(list.subList(0, 5));
        BigInteger f = BigInteger.ONE; for (int i = 2; i <= 100; ++i) f = f.multiply(BigInteger.valueOf(i)); System.out.println(f); System.out.println(f.mod(BigInteger.valueOf(1000003)) + " " + f.bitLength() + " " + new BigDecimal("1").divide(new BigDecimal("7"), 40, RoundingMode.HALF_UP));
        for (String bad : new String[]{"12x", "", "99999999999", "-"}) try { Integer.parseInt(bad); } catch (NumberFormatException e) { System.out.println(e.getMessage()); }
        Random values = new Random(1); StringBuilder all = new StringBuilder(); for (int i = 0; i < 1000; ++i) { double d = Double.longBitsToDouble(values.nextLong()); all.append(d).append(' '); if (Double.parseDouble(Double.toString(d)) != d && d == d) all.append("? "); all.append((float) (values.nextDouble() * 1000)).append(i % 10 == 9 ? "\n" : " "); } System.out.print(all);
        System.out.println(new Random(42).nextGaussian() > -10); System.out.println(Math.sqrt(2) + " " + Math.floor(-1.5) + " " + Math.round(2.5) + " " + Math.max(1, 2) + " " + StrictMath.log(10) + " " + StrictMath.log(1e-310) + " " + Math.abs(-3.5f));
        double logs = 0; for (int i = 1; i < 2000; ++i) logs += StrictMath.log(i * 0.37) * i; System.out.println(logs);
        Object strong = new Object(); WeakReference<Object> w1 = new WeakReference<Object>(strong), w2 = new WeakReference<Object>(new Object()); ReferenceQueue<Object> queue = new ReferenceQueue<Object>(); PhantomReference<Object> p = new PhantomReference<Object>(new Object(), queue); SoftReference<Object> soft = new SoftReference<Object>(new Object());
        WeakHashMap<Object, String> weak = new WeakHashMap<Object, String>(); weak.put(new Object(), "gone"); weak.put(strong, "kept"); use(50); System.gc(); use(50); System.gc(); System.out.println((w1.get() == strong) + " " + (w2.get() == null) + " " + (soft.get() != null) + " " + (queue.remove(5000) == p)); Thread.sleep(20); System.out.println(weak.size());
        drop(20); use(50); long until = System.currentTimeMillis() + 5000; synchronized (Library.class) { while (Ended.count < 20 && System.currentTimeMillis() < until) { System.gc(); Library.class.wait(20); } } System.out.println(Ended.count);
        System.out.println("a,b,,c".split(",").length + " " + "Hello World".replaceAll("[aeiou]", "*") + " " + "x-y".replace('-', '+') + " " + " trim ".trim() + " " + "abc".toUpperCase() + " " + "MiXed".toLowerCase() + " " + "abcabc".lastIndexOf("bc") + " " + "a".compareTo("b") + " " + String.valueOf(new char[]{'o', 'k'}) + " " + "abc".hashCode());
        Matcher m = Pattern.compile("(\\w+)@(\\w+)\\.com").matcher("me@here.com you@there.com"); while (m.find()) System.out.println(m.group(1) + " at " + m.group(2));
        System.out.println(EnumSet.of(Day.MON, Day.WED) + " " + Day.valueOf("TUE") + " " + new EnumMap<Day, String>(Collections.singletonMap(Day.TUE, "t"))); try { Day.valueOf("SUN"); } catch (IllegalArgumentException e) { System.out.println(e.getMessage()); }
        System.out.println(Integer.toBinaryString(10) + " " + Long.toHexString(-1L) + " " + Integer.bitCount(255) + " " + Long.numberOfTrailingZeros(8) + " " + Integer.reverse(1) + " " + Character.isLetter('\u00e9') + " " + Character.getNumericValue('7') + " " + Integer.valueOf(127).equals(127) + " " + Integer.toString(-255, 16));
        System.out.println(new String("h\u00e9llo \u20ac".getBytes("UTF-8"), "UTF-8").length() + " " + "\u20ac".getBytes("UTF-8").length + " " + "\u00e9".getBytes("ISO-8859-1").length + " " + "ab".getBytes("UTF-16").length);
        LinkedList<String> linked = new LinkedList<String>(Arrays.asList("a", "b", "c")); linked.addFirst("z"); linked.removeLast(); Iterator<String> it = linked.iterator(); it.next(); it.remove(); System.out.println(linked); try { for (String x : linked) linked.add(x); } catch (ConcurrentModificationException e) { System.out.println("modified"); }
        PriorityQueue<Integer> pq = new PriorityQueue<Integer>(Arrays.asList(5, 1, 4)); System.out.println(pq.poll() + " " + pq.poll()); BitSet bits = new BitSet(); bits.set(3); bits.set(70); System.out.println(bits); Object[] copy = Arrays.copyOf(new String[]{"q"}, 3); System.out.println(Arrays.toString(copy) + Arrays.deepToString(new int[][]{{1}, {2, 3}}) + Arrays.hashCode(new int[]{1, 2}));
        System.out.println(UUID.nameUUIDFromBytes("x".getBytes("UTF-8")) + " " + new StringTokenizer("a b c").countTokens());
        java.io.ByteArrayOutputStream bytes = new java.io.ByteArrayOutputStream(); java.io.ObjectOutputStream out = new java.io.ObjectOutputStream(bytes); out.writeObject(new ArrayList<Object>(Arrays.asList("serial", 5, Day.TUE, 1.5, new Kept(7)))); out.close(); System.out.println(bytes.size() + " " + Arrays.hashCode(bytes.toByteArray()));
    }
}
