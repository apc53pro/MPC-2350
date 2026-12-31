// smaller: less
// swapping: less
// settings: -Xmx8m
// reference: -Xmx64m -XX:+UseSerialGC
import java.util.*;
/** The heap is full and stays full while the program goes on: with new classes, several threads, and holes in it. */
public class FullKeep {
    static class Fresh { static final String TEXT = "constant" + 1; static final String S = "const"; static int v = 5; int z = 3; }
    static HashMap<Integer, Object> map = new HashMap<Integer, Object>();
    static int ended, size = 1, rounds = 3;
    static byte[] pages(int n) { return new byte[4096 * n - 100]; }
    static synchronized void end() { ++ended; }
    static void keep() {
        int n = 0; try { for (;; ++n) map.put(n, new int[n % 40 * size]); } catch (OutOfMemoryError e) { System.out.println("full " + (n > 1000)); }
        boolean good = true; int seen = 0; for (Object o : map.values()) { ++seen; for (int v : (int[]) o) if (v != 0) good = false; } if (seen < n) good = false;
        for (int k = 0; k < 3; ++k) for (int i = 0; i < n; ++i) if (((int[]) map.get(i)).length != i % 40 * size) good = false;      // short-lived objects still fit
        Class<?> c = null; try { c = Class.forName("FullKeep$Fresh"); } catch (Throwable e) { }
        map = new HashMap<Integer, Object>();
        System.out.println(good + " " + Fresh.v + Fresh.S + Fresh.TEXT + new Fresh[2].length + new Fresh().z);
    }
    static void holes() {
        ArrayList<byte[]> l = new ArrayList<byte[]>(), two = new ArrayList<byte[]>();
        try {
            for (int i = 0; i < 1800; ++i) l.add(pages(1));
            for (int i = 0; i < 1800; i += 2) l.set(i, null);
            for (int i = 0; i < 500; ++i) two.add(pages(2));
            for (int i = 0; i < 500; i += 2) two.set(i, null);
            for (int i = 0; i < 185; ++i) two.add(pages(3));
        } catch (OutOfMemoryError e) { }            // allowed: our objects never move
        l = two = null;
        System.out.println(pages(500).length);
    }
    public static void main(String[] args) throws Exception {
        if (args.length > 0) { size = 25; rounds = 1; }
        for (int round = 0; round < rounds; ++round) keep();
        Thread[] t = new Thread[4];
        for (int i = 0; i < t.length; ++i) t[i] = new Thread() { public void run() { for (int k = 0; k < 13 * rounds; ++k) { ArrayList<Object> l = new ArrayList<Object>(); try { for (;;) l.add(new int[10000]); } catch (OutOfMemoryError e) { l = null; } } end(); } };
        for (Thread x : t) x.start(); for (Thread x : t) x.join();
        System.out.println("ended " + ended);
        holes();
    }
}
