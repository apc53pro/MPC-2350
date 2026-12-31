import java.io.*;
import java.util.*;

/** java.io on files and folders, all below the current one. Prints no message texts of the system, which differ. */
public class Files1 {
    static String why(IOException e) { String m = e.getMessage(); return e.getClass().getSimpleName() + (m == null ? "" : ": " + m.replace('\\', '/').replaceAll(" \\(.*", "")); }
    static byte[] all(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f)) { ByteArrayOutputStream o = new ByteArrayOutputStream(); byte[] b = new byte[777]; for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n); return o.toByteArray(); }
    }
    static void names(File f) { String[] s = f.list(); if (s != null) Arrays.sort(s); System.out.println(f.getName() + " " + Arrays.toString(s)); }

    static void streams() throws IOException {
        File f = new File("one.bin");
        byte[] data = new byte[20000];
        new Random(5).nextBytes(data);
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(data[0]); o.write(data, 1, 9999); o.write(data, 10000, 10000); }
        System.out.println(f.length() + " " + Arrays.equals(data, all(f)) + " " + f.exists() + f.isFile() + f.isDirectory() + f.canRead());
        try (FileOutputStream o = new FileOutputStream(f, true)) { o.write(7); o.write(new byte[] {8, 9}); }
        try (FileInputStream in = new FileInputStream(f)) {
            System.out.println(in.available() + " " + in.skip(19999) + " " + in.available() + " " + (in.read() == (data[19999] & 255)) + " " + in.read() + in.read() + in.read() + " " + in.read() + " " + in.available() + " " + in.read(new byte[3]) + in.read(new byte[0]));
            in.close(); in.close();
            try { in.read(); } catch (IOException e) { System.out.println(why(e)); }
        }
        new FileOutputStream(f).close();
        System.out.println(f.length() + " " + new FileInputStream(f).read());
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream("text.txt"), "UTF-8"))) { w.print("a line\n\u00e4\u20ac\n"); w.printf("%d %s%n".replace("%n", "\n"), 5, "x"); }
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream("text.txt"), "UTF-8"))) { for (String s; (s = r.readLine()) != null; ) System.out.println(s.length() + " " + (int) s.charAt(0)); }
        try (FileWriter w = new FileWriter("text.txt", true)) { w.write("end"); }
        System.out.println(new File("text.txt").length());
    }

    static void random() throws IOException {
        File f = new File("random.bin");
        try (RandomAccessFile r = new RandomAccessFile(f, "rw")) {
            r.writeInt(0x01020304); r.writeUTF("h\u00e9"); r.writeDouble(1.5); r.write(new byte[5000], 0, 5000);
            System.out.println(r.length() + " " + r.getFilePointer());
            r.seek(0);
            System.out.println(r.readInt() + " " + (int) r.readUTF().charAt(1) + " " + r.readDouble() + " " + r.getFilePointer());
            r.seek(2); r.write(99); r.seek(0); System.out.println(Integer.toHexString(r.readInt()));
            r.seek(6000); r.writeByte(5); System.out.println(r.length());
            r.setLength(100); System.out.println(r.length() + " " + r.getFilePointer() + " " + r.read());
            r.setLength(9000); System.out.println(r.length() + " " + r.getFilePointer() + " " + r.read());
            r.seek(8999); System.out.println(r.read() + " " + r.read());
            r.setLength(0); System.out.println(r.length() + " " + r.getFilePointer());
            try { r.seek(-1); } catch (IOException e) { System.out.println(e.getClass().getSimpleName()); }
            try { r.readInt(); } catch (IOException e) { System.out.println(why(e)); }
            r.writeBytes("line one\r\nline two"); r.seek(0); System.out.println(r.readLine() + "|" + r.readLine() + "|" + r.readLine());
        }
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) { r.write(1); } catch (IOException e) { System.out.println(e.getClass().getSimpleName()); }
        try { new RandomAccessFile("none.bin", "r"); } catch (IOException e) { System.out.println(why(e)); }
    }

    static void folders() throws IOException {
        File d = new File("top"), deep = new File(d, "a/b/c");
        System.out.println(deep.mkdir() + " " + deep.mkdirs() + " " + deep.mkdirs() + " " + deep.isDirectory() + " " + d.length());
        System.out.println(new File(d, "x").createNewFile() + " " + new File(d, "x").createNewFile() + " " + new File(d, "y.txt").createNewFile());
        names(d); names(new File("none")); names(new File(d, "x"));
        System.out.println(d.listFiles(new FilenameFilter() { public boolean accept(File f, String s) { return s.endsWith(".txt"); } })[0].getName());
        System.out.println(d.delete() + " " + new File(d, "x").delete() + " " + new File(d, "x").delete() + " " + deep.delete());
        System.out.println(new File(d, "y.txt").renameTo(new File("moved.txt")) + " " + new File("moved.txt").exists() + " " + new File("none").renameTo(new File("other")));
        System.out.println(new File(d, "a").renameTo(new File("aa")) + " " + new File("aa/b").isDirectory());
        for (String s : new String[] {"none", "none/deeper", "aa"}) {
            try { new FileInputStream(s); } catch (IOException e) { System.out.println(why(e)); }
            try { new FileOutputStream(s.equals("none") ? "none/x" : s); } catch (IOException e) { System.out.println(why(e)); }
        }
        try { new File("no/such").createNewFile(); } catch (IOException e) { System.out.println(e.getClass().getSimpleName()); }
        File t = File.createTempFile("abc", ".t", new File("aa"));
        System.out.println(t.getName().startsWith("abc") + " " + t.getName().endsWith(".t") + " " + t.exists() + " " + t.length() + " " + t.delete());
        System.out.println(new File("aa/../top/./a/..").getCanonicalFile().getName() + " " + new File("").getAbsoluteFile().equals(new File(System.getProperty("user.dir"))));
        System.out.println((new File("moved.txt").lastModified() > 0) + " " + new File("none").lastModified());
        StringBuilder many = new StringBuilder();
        File m = new File("many"); m.mkdir();
        for (int i = 0; i < 60; ++i) new File(m, "a-rather-long-file-name-so-that-the-list-gets-larger-than-a-page-" + i).createNewFile();
        String[] s = m.list(); Arrays.sort(s); System.out.println(s.length + " " + s[0] + " " + s[59]);
    }

    public static void main(String[] args) throws Exception {
        streams(); random(); folders();
        Properties p = new Properties();
        p.setProperty("b", "two words"); p.setProperty("a", "=:\u00e9");
        try (FileOutputStream o = new FileOutputStream("p.properties")) { p.store(o, "c"); }
        Properties q = new Properties();
        try (FileReader r = new FileReader("p.properties")) { q.load(r); }
        System.out.println(p.equals(q));
        try (Scanner sc = new Scanner(new File("text.txt"), "UTF-8")) { System.out.println(sc.nextLine()); }
        FileOutputStream a = new FileOutputStream("shared.txt"); FileInputStream b = new FileInputStream("shared.txt");
        a.write(65); System.out.println(b.read() + " " + b.read()); a.write(66); a.getFD().sync(); System.out.println(b.read()); a.close(); b.close();
        System.out.println(new File("shared.txt").delete());
    }
}
