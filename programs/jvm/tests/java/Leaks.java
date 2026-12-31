import java.io.*;
import java.util.*;
import java.util.zip.*;

/** Programs that close nothing: real Java's collector closes it for them. And many class loaders, and a jar that is written again. */
public class Leaks {
    static class Own extends ClassLoader {
        final byte[] bytes;
        Own(byte[] bytes) { super(Leaks.class.getClassLoader()); this.bytes = bytes; }
        Class<?> make() { return defineClass("Leaks$Small", bytes, 0, bytes.length); }
    }
    public static class Small { @Override public String toString() { return "small"; } }
    static class Asks extends SecurityManager { String names() { StringBuilder b = new StringBuilder(); for (Class<?> c : getClassContext()) b.append(c.getName()).append(' '); return b.toString(); } }

    static void zip(File f, String text) throws IOException { try (ZipOutputStream o = new ZipOutputStream(new FileOutputStream(f))) { o.putNextEntry(new ZipEntry("e")); o.write(text.getBytes()); } }
    static String first(ZipFile z) throws IOException { return new BufferedReader(new InputStreamReader(z.getInputStream(z.getEntry("e")))).readLine(); }

    public static void main(String[] args) throws Exception {
        File f = new File("leak.txt"), z = new File("leak.zip");
        try (FileWriter w = new FileWriter(f)) { w.write("x"); }
        int n = 0;
        for (int i = 0; i < 700; ++i) n += new FileInputStream(f).read();
        for (int i = 0; i < 100; ++i) n += new RandomAccessFile(f, "r").read();
        System.out.println(n);
        zip(z, "one");
        for (int i = 0; i < 300; ++i) if (!first(new ZipFile(z)).equals("one")) System.out.println("wrong");
        zip(z, "second");
        System.out.println(first(new ZipFile(z)));
        for (int i = 0; i < 4000; ++i) { Inflater x = new Inflater(); x.setInput(new byte[] {1}); }
        for (int i = 0; i < 300; ++i) { Deflater x = new Deflater(); x.setInput(new byte[] {1}); }
        System.out.println("zip");
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (InputStream in = Leaks.class.getResourceAsStream("Leaks$Small.class")) { for (int b; (b = in.read()) >= 0;) o.write(b); }
        Set<Class<?>> all = new HashSet<>();
        for (int i = 0; i < 300; ++i) { Class<?> c = new Own(o.toByteArray()).make(); if (!c.newInstance().toString().equals("small")) System.out.println("wrong"); all.add(c); }
        System.out.println(all.size());
        System.out.println(new Asks().names());
    }
}
