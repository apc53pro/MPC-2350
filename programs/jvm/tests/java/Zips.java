import java.io.*;
import java.util.*;
import java.util.jar.*;
import java.util.zip.*;

/** java.util.zip and java.util.jar: contents, never packed bytes or sizes, which differ from zlib's. */
public class Zips {
    static byte[] text(int n) { StringBuilder b = new StringBuilder(); for (int i = 0; b.length() < n; ++i) b.append("line ").append(i * i).append(i % 3 == 0 ? "\n" : " and "); return b.substring(0, n).getBytes(); }
    static byte[] noise(int n) { byte[] b = new byte[n]; new Random(9).nextBytes(b); return b; }
    static byte[] all(InputStream in, int piece) throws IOException { ByteArrayOutputStream o = new ByteArrayOutputStream(); byte[] b = new byte[piece]; for (int n; (n = in.read(b)) >= 0; ) o.write(b, 0, n); in.close(); return o.toByteArray(); }
    static final byte[][] DATA = {{}, {5}, text(20000), noise(9000), new byte[50000]};

    static void sums() {
        CRC32 c = new CRC32(); Adler32 a = new Adler32();
        for (byte[] d : DATA) { c.update(d); a.update(d, 0, d.length); System.out.println(Long.toHexString(c.getValue()) + " " + Long.toHexString(a.getValue())); }
        c.reset(); c.update(200); a.reset(); a.update(200); System.out.println(c.getValue() + " " + a.getValue());
        java.nio.ByteBuffer b = java.nio.ByteBuffer.allocateDirect(100); for (int i = 0; i < 100; ++i) b.put((byte) i); b.flip();
        c.reset(); c.update(b); System.out.println(c.getValue() + " " + b.remaining());
    }

    static void direct() throws Exception {
        for (byte[] d : DATA) for (int level : new int[] {-1, 0, 9}) for (boolean raw : new boolean[] {false, true}) {
            Deflater z = new Deflater(level, raw);
            z.setInput(d); z.finish();
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[100];
            while (!z.finished()) o.write(b, 0, z.deflate(b));
            Inflater u = new Inflater(raw);
            byte[] p = o.toByteArray(), got = new byte[d.length + 1];
            int in = 0, out = 0;
            while (!u.finished()) {
                if (u.needsInput() && in < p.length) { int n = Math.min(70, p.length - in); u.setInput(p, in, n); in += n; }
                out += u.inflate(got, out, Math.min(333, got.length - out));
            }
            System.out.print(out == d.length && Arrays.equals(Arrays.copyOf(got, out), d) && z.getTotalIn() == d.length && z.getTotalOut() == p.length && u.getTotalIn() == p.length && u.getRemaining() == 0 ? "ok " : "WRONG ");
            if (!raw) System.out.print(z.getAdler() == u.getAdler() ? "= " : "/= ");
            z.end(); u.end();
        }
        System.out.println();
        Deflater z = new Deflater(); z.setDictionary("words and more words".getBytes()); z.setInput("more words and words".getBytes()); z.finish();
        byte[] p = new byte[100]; int n = z.deflate(p);
        Inflater u = new Inflater(); u.setInput(p, 0, n);
        byte[] got = new byte[50];
        System.out.println(u.inflate(got) + " " + u.needsDictionary() + " " + Integer.toHexString(u.getAdler()));
        u.setDictionary("words and more words".getBytes());
        System.out.println(new String(got, 0, u.inflate(got)) + " " + u.finished());
        u.reset(); u.setInput(new byte[] {1, 2, 3, 4});
        try { u.inflate(got); } catch (DataFormatException e) { System.out.println(e.getMessage()); }
        z.reset(); z.setInput(new byte[10]); p[0] = 0; n = z.deflate(p, 0, 100, Deflater.SYNC_FLUSH);
        u.reset(); u.setInput(p, 0, n); System.out.println(u.inflate(got) + " " + u.finished() + " " + z.deflate(p, 0, 100, Deflater.SYNC_FLUSH));
        z.end();
        try { z.deflate(p); } catch (NullPointerException e) { System.out.println("ended"); }
    }

    static void gzip() throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (GZIPOutputStream g = new GZIPOutputStream(o)) { g.write(DATA[2]); g.write(7); }
        byte[] p = o.toByteArray();
        System.out.println(Arrays.equals(Arrays.copyOf(all(new GZIPInputStream(new ByteArrayInputStream(p)), 100), 20000), DATA[2]));
        p[p.length - 6] ^= 1;
        try { all(new GZIPInputStream(new ByteArrayInputStream(p)), 1000); } catch (IOException e) { System.out.println(e); }
        try { all(new GZIPInputStream(new ByteArrayInputStream(p, 0, p.length / 2)), 1000); } catch (IOException e) { System.out.println(e); }
        try { new GZIPInputStream(new ByteArrayInputStream(new byte[20])); } catch (IOException e) { System.out.println(e); }
        ByteArrayOutputStream q = new ByteArrayOutputStream();
        DeflaterOutputStream d = new DeflaterOutputStream(q, true); d.write(DATA[2], 0, 500); d.flush();
        InflaterInputStream i = new InflaterInputStream(new ByteArrayInputStream(q.toByteArray()));
        byte[] b = new byte[500]; new DataInputStream(i).readFully(b); System.out.println(Arrays.equals(b, Arrays.copyOf(DATA[2], 500)));
    }

    static void files() throws IOException {
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream("a.zip"))) {
            z.setComment("about it");
            for (int i = 0; i < DATA.length; ++i) {
                ZipEntry e = new ZipEntry("dir/data" + i);
                e.setTime(1000000000000L);
                if (i == 3) { CRC32 c = new CRC32(); c.update(DATA[i]); e.setMethod(ZipEntry.STORED); e.setSize(DATA[i].length); e.setCrc(c.getValue()); }
                if (i == 2) { e.setComment("two"); e.setExtra(new byte[] {1, 2, 3, 0, 9, 9, 9}); }
                z.putNextEntry(e); z.write(DATA[i]); z.closeEntry();
            }
            z.putNextEntry(new ZipEntry("dir/")); z.putNextEntry(new ZipEntry("sp\u00e4t")); z.write(1);
            try { z.putNextEntry(new ZipEntry("dir/data0")); } catch (ZipException e) { System.out.println(e.getMessage()); }
        }
        try (ZipFile z = new ZipFile("a.zip"); ZipFile again = new ZipFile(new File("./a.zip"))) {
            System.out.println(z.size() + " " + z.getComment() + " " + z.getName());
            for (Enumeration<? extends ZipEntry> i = z.entries(); i.hasMoreElements(); ) {
                ZipEntry e = i.nextElement();
                byte[] b = all(z.getInputStream(e), 700);
                System.out.println(e.getName().replace("\u00e4", "ae") + " " + e.getSize() + " " + Long.toHexString(e.getCrc()) + " " + e.getMethod() + " " + e.isDirectory() + " " + e.getComment() + " " + (e.getExtra() == null ? 0 : e.getExtra().length) + " " + b.length + " " + (e.getSize() == b.length) + " " + (e.getName().startsWith("dir/data") ? Arrays.equals(b, DATA[e.getName().charAt(8) - '0']) + " " + (e.getTime() == 1000000000000L) : ""));
            }
            System.out.println(z.getEntry("none") + " " + z.getEntry("dir") + " " + again.getEntry("dir/data1").getSize());
            InputStream in = again.getInputStream(again.getEntry("dir/data3")); System.out.println(in.available() + " " + in.skip(8999) + " " + (in.read() == (DATA[3][8999] & 255)) + " " + in.read());
            z.close();
            try { z.getEntry("dir"); } catch (IllegalStateException e) { System.out.println(e.getMessage()); }
        }
        try (ZipInputStream z = new ZipInputStream(new FileInputStream("a.zip"))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) { ByteArrayOutputStream o = new ByteArrayOutputStream(); for (int c; (c = z.read()) >= 0; ) o.write(c); System.out.print(e.getName().length() + ":" + o.size() + " "); }
            System.out.println();
        }
        byte[] whole = all(new FileInputStream("a.zip"), 4096);
        try (FileOutputStream o = new FileOutputStream("cut.zip")) { o.write(whole, 0, whole.length - 300); }
        for (String s : new String[] {"cut.zip", "none.zip", "empty.zip"}) {
            if (s.startsWith("e")) new File(s).createNewFile();
            try { new ZipFile(s); } catch (IOException e) { System.out.println(s + " " + e.getClass().getName()); }
        }
        int at = 30 + 9 + 30 + 9 + 200;
        for (int i = at; i < at + 1500; ++i) whole[i] ^= 0x55;
        try (FileOutputStream o = new FileOutputStream("bad.zip")) { o.write(whole); }
        try (ZipFile z = new ZipFile("bad.zip")) { System.out.println(all(z.getInputStream(z.getEntry("dir/data3")), 512).length); all(z.getInputStream(z.getEntry("dir/data2")), 512); System.out.println("nothing"); } catch (IOException e) { System.out.println(e.getClass().getName()); }
        System.out.println(new File("a.zip").delete() + " " + new File("bad.zip").delete());
    }

    static void jars() throws IOException {
        Manifest m = new Manifest();
        m.getMainAttributes().put(Attributes.Name.MANIFEST_VERSION, "1.0");
        m.getMainAttributes().put(Attributes.Name.MAIN_CLASS, "some.Name");
        m.getMainAttributes().putValue("Long", new String(new char[200]).replace('\0', 'x'));
        m.getEntries().put("a/b", new Attributes()); m.getAttributes("a/b").putValue("Sealed", "true");
        try (JarOutputStream j = new JarOutputStream(new FileOutputStream("j.jar"), m)) { j.putNextEntry(new JarEntry("a/b")); j.write(DATA[2]); }
        try (JarFile j = new JarFile("j.jar")) {
            Manifest n = j.getManifest();
            System.out.println(n.equals(m) + " " + n.getMainAttributes().getValue("main-class") + " " + n.getMainAttributes().getValue("Long").length() + " " + j.getJarEntry("a/b").getAttributes().getValue("Sealed") + " " + j.size());
            System.out.println(Arrays.equals(all(j.getInputStream(j.getEntry("a/b")), 3000), DATA[2]));
        }
        try (JarInputStream j = new JarInputStream(new FileInputStream("j.jar"))) { System.out.println(j.getManifest().equals(m) + " " + j.getNextJarEntry().getName()); }
    }
    public static void main(String[] args) throws Exception { sums(); direct(); gzip(); files(); jars(); }
}
