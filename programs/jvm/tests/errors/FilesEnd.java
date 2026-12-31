import java.io.*;
/** Leaves without closing its file. */
public class FilesEnd {
    static FileOutputStream kept;
    public static void main(String[] a) throws Exception {
        kept = new FileOutputStream("end.txt");
        for (int i = 0; i < 5000; ++i) kept.write('a' + i % 26);
        if (a[0].equals("exit")) System.exit(3);
        if (a[0].equals("throw")) throw new IllegalStateException("on purpose");
    }
}
