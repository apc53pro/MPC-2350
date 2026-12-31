// changing: \b\d+ ms\b
import java.io.*;
import java.lang.reflect.Method;
import java.util.*;
import java.util.function.IntBinaryOperator;
import java.util.stream.*;
import java.util.zip.*;

/** Milestone 3's test on the board: files, jars, threads, lambdas, reflection and mathematics, each checked and timed. */
public class Real {
    interface Part { boolean run() throws Exception; }
    static final int SIZE = 100_000;
    static final StringBuilder wrong = new StringBuilder();
    static int total;

    static void part(String name, Part p) {
        long start = System.nanoTime();
        boolean right;
        try { right = p.run(); } catch (Exception | Error e) { e.printStackTrace(); right = false; }
        System.out.println("part " + name + (right ? " ok " : " WRONG ") + (System.nanoTime() - start) / 1000000 + " ms");
        if (!right) wrong.append(' ').append(name);
    }
    static byte at(int i) { return (byte) (i * 31 ^ i >> 8); }
    static boolean same(InputStream in, int bytes) throws IOException {
        byte[] b = new byte[8192];
        int at = 0;
        for (int n; (n = in.read(b)) >= 0;) for (int i = 0; i < n; ++i) if (b[i] != at(at++)) return false;
        return at == bytes;
    }
    static synchronized void add(int n) { total += n; }
    public static int twice(int n) { return 2 * n; }

    public static void main(String[] args) {
        File f = new File("real.tmp"), g = new File("real2.tmp");
        part("write-bytes", () -> {
            try (RandomAccessFile r = new RandomAccessFile(f, "rw")) { r.setLength(0); for (int i = 0; i < SIZE; ++i) r.write(at(i)); return r.length() == SIZE; }
        });
        part("read-bytes", () -> {
            try (InputStream in = new FileInputStream(f)) { for (int i = 0; i < SIZE; ++i) if ((byte) in.read() != at(i)) return false; return in.read() == -1; }
        });
        part("write-blocks", () -> {
            byte[] b = new byte[SIZE];
            for (int i = 0; i < SIZE; ++i) b[i] = at(i);
            try (OutputStream out = new FileOutputStream(g)) { for (int i = 0; i < SIZE; i += 10_000) out.write(b, i, 10_000); }
            return g.length() == SIZE;
        });
        part("read-blocks", () -> { try (InputStream in = new FileInputStream(g)) { return same(in, SIZE); } });
        part("append", () -> {
            try (OutputStream out = new FileOutputStream(g, true)) { for (int i = SIZE; i < SIZE + 5000; ++i) out.write(at(i)); }
            try (InputStream in = new FileInputStream(g)) { return same(in, SIZE + 5000); }
        });
        part("rename-delete", () -> f.delete() && g.renameTo(f) && !g.exists() && f.length() == SIZE + 5000 && f.delete() && !f.exists());
        File classes = new File(System.getProperty("java.class.path"));
        part("list", () -> { String[] names = classes.list(); return names.length > 50 && Arrays.asList(names).contains("Real.class"); });
        part("jar", () -> {
            try (ZipFile z = new ZipFile(new File(classes, "small.jar"))) {
                int bytes = 0;
                for (ZipEntry e : Collections.list(z.entries())) { CRC32 c = new CRC32(); try (InputStream in = z.getInputStream(e)) { for (int b; (b = in.read()) >= 0; ++bytes) c.update(b); } if (c.getValue() != e.getCrc()) return false; }
                return bytes > 1000;
            }
        });
        part("threads", () -> {
            Thread[] all = new Thread[4];
            for (int i = 0; i < 4; ++i) (all[i] = new Thread(() -> { for (int k = 1; k <= 5000; ++k) add(k); })).start();
            for (Thread t : all) t.join();
            return total == 4 * 5000 * 5001 / 2;
        });
        part("stream", () -> IntStream.rangeClosed(1, 2000).filter(i -> i % 3 == 0).mapToObj(Integer::toString).collect(Collectors.groupingBy(String::length, TreeMap::new, Collectors.counting())).toString().equals("{1=3, 2=30, 3=300, 4=333}"));
        part("lambda", () -> { int sum = 0; for (int i = 0; i < 20000; ++i) { int k = i; IntBinaryOperator o = (a, b) -> a + b + k; sum += o.applyAsInt(1, 2); } return sum == 60000 + 199990000; });
        part("reflection", () -> { Method m = Real.class.getMethod("twice", int.class); int n = 0; for (int i = 0; i < 500; ++i) n += (Integer) m.invoke(null, i); return n == 249500; });
        part("mathematics", () -> {
            long h = 0;
            for (int i = 1; i <= 1000; ++i) h = h * 31 + Double.doubleToLongBits(StrictMath.sin(i * 0.37) + StrictMath.pow(i, 0.3) + StrictMath.log(i) * StrictMath.atan2(i, 3));
            if (h != HASH) System.out.println("hash " + h);
            return h == HASH;
        });
        System.out.println(wrong.length() == 0 ? "all right" : "wrong:" + wrong);
    }
    static final long HASH = -8753064090005694318L;
}
