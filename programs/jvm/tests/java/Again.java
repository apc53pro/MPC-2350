import java.io.*;

// The same files read again and again while they are written, renamed and made anew: a VM that keeps files open must not show old contents.
public class Again {
    static byte[] bytes(int seed, int count) { byte[] b = new byte[count]; for (int i = 0; i < count; ++i) b[i] = (byte) (seed * 31 + i * 7 + (i >> 8)); return b; }
    static void write(File f, byte[] b) throws IOException { FileOutputStream out = new FileOutputStream(f); out.write(b); out.close(); }
    static String read(File f) throws IOException {
        if (!f.exists()) return f.getName() + " is not there";
        FileInputStream in = new FileInputStream(f);
        byte[] b = new byte[5000];
        int n, all = 0, sum = 0;
        while ((n = in.read(b)) > 0) { for (int i = 0; i < n; ++i) sum = sum * 31 + b[i]; all += n; }
        in.close();
        return all + " bytes, " + sum;
    }
    static void show(String what, File f) throws IOException { for (int i = 0; i < 5; ++i) { String s = read(f); if (i == 0 || i == 4) System.out.println(what + " " + s); } }

    public static void main(String[] args) throws Exception {
        File top = new File("again"), folder = new File(top, "inner");
        System.out.println(folder.mkdirs());
        File a = new File(folder, "a.bin"), b = new File(folder, "b.bin"), other = new File(folder, "A.BIN");
        write(a, bytes(1, 20000));
        show("first", a);
        write(a, bytes(2, 30000));
        show("written", a);
        show("in capitals", other);
        write(other, bytes(3, 12288));                      // whole sectors, like a folder
        show("written in capitals", a);
        System.out.println(a.isFile() + " " + a.isDirectory() + " " + a.length());
        RandomAccessFile r = new RandomAccessFile(a, "rw");
        int sum = 0;
        for (int i = 0; i < 40; ++i) {
            r.seek(i * 300 % 12000); sum = sum * 31 + r.read(); sum = sum * 31 + r.read();
            r.seek(i * 300 % 12000); r.write(i); if (i % 10 == 9) r.getFD().sync();
        }
        r.setLength(9000);
        r.close();
        System.out.println(sum);
        show("in pieces", a);
        System.out.println(a.renameTo(b));
        show("renamed", b);
        System.out.println(read(a));
        write(a, bytes(4, 25000));
        show("made anew", a);
        show("the other", b);
        File moved = new File("moved");
        System.out.println(top.renameTo(moved));
        System.out.println(read(a) + ", " + read(new File(moved, "inner/a.bin")));
        for (int i = 0; i < 3; ++i) System.out.println(read(new File(moved, "inner/b.bin")));
        System.out.println(folder.mkdirs());
        write(b, bytes(5, 700));
        show("at the old place", b);
        System.out.println(b.delete() + " " + b.exists() + " " + read(b));
        File[] four = new File[4];
        for (int i = 0; i < 4; ++i) write(four[i] = new File(folder, "f" + i), bytes(10 + i, 9000));
        for (int round = 0; round < 20; ++round) {
            sum = 0;
            for (File f : four) { read(f); sum += read(f).hashCode(); }
            if (round % 19 == 0) System.out.println("four " + sum);
        }
        for (File f : four) if (!f.delete()) System.out.println("still used: " + f);
        System.out.println(new File(moved, "inner/a.bin").delete() + " " + new File(moved, "inner/b.bin").delete() + " " + new File(moved, "inner").delete() + " " + moved.delete() + " " + folder.delete() + " " + top.delete());
    }
}
