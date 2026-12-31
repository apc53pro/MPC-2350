import java.io.*;
import java.nio.*;
import java.nio.channels.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.nio.file.attribute.*;
import java.util.*;

/** java.nio.file and file channels, below the current folder. */
public class Files2 {
    interface Act { void run() throws IOException; }
    static void fails(Act a) { try { a.run(); System.out.println("nothing"); } catch (IOException e) { System.out.println(e.getClass().getName()); } }
    static String slashes(Object p) { return p.toString().replace('\\', '/'); }
    static final Path TOP = Paths.get("top");

    static void files() throws IOException {
        Path a = TOP.resolve("a.txt"), b = TOP.resolve("b.txt");
        Files.createDirectories(TOP.resolve("one/two/three"));
        Files.createDirectories(TOP.resolve("one/two"));
        Files.write(a, "first\ns\u00e9cond\n\n".getBytes(StandardCharsets.UTF_8));
        Files.write(TOP.resolve("lines"), Arrays.asList("x", "", "yy"), StandardCharsets.UTF_8);
        System.out.println(Files.readAllLines(TOP.resolve("lines"), StandardCharsets.UTF_8));
        System.out.println(Files.readAllLines(a, StandardCharsets.UTF_8).size() + " " + (Files.size(a) > 10) + " " + Files.isDirectory(a) + Files.isRegularFile(a) + Files.exists(a) + Files.notExists(b) + Files.isReadable(a) + Files.isWritable(a));
        Files.write(b, new byte[] {1, 2, 3});
        Files.write(b, new byte[] {4}, StandardOpenOption.APPEND);
        System.out.println(Arrays.toString(Files.readAllBytes(b)));
        Files.write(b, new byte[] {9}, StandardOpenOption.WRITE);
        System.out.println(Arrays.toString(Files.readAllBytes(b)));
        try (BufferedReader r = Files.newBufferedReader(a, StandardCharsets.UTF_8)) { System.out.println(r.readLine() + " " + r.readLine().length()); }
        try (BufferedWriter w = Files.newBufferedWriter(TOP.resolve("w"), StandardCharsets.US_ASCII)) { w.write("written"); }
        try (InputStream in = Files.newInputStream(TOP.resolve("w"))) { System.out.println(in.available() + " " + (char) in.read()); }
        fails(new Act() { public void run() throws IOException { Files.copy(a, b); } });
        Files.copy(a, b, StandardCopyOption.REPLACE_EXISTING);
        System.out.println(Files.size(a) == Files.size(b));
        Files.copy(a, TOP.resolve("dated"), StandardCopyOption.COPY_ATTRIBUTES);
        System.out.println(Files.copy(new ByteArrayInputStream(new byte[9999]), TOP.resolve("stream")) + " " + Files.size(TOP.resolve("stream")));
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        System.out.println(Files.copy(TOP.resolve("stream"), o) + " " + o.size());
        fails(new Act() { public void run() throws IOException { Files.move(a, b); } });
        Files.move(a, b, StandardCopyOption.REPLACE_EXISTING);
        System.out.println(Files.exists(a) + " " + Files.exists(b));
        Files.move(TOP.resolve("one"), TOP.resolve("uno"));
        System.out.println(Files.isDirectory(TOP.resolve("uno/two/three")));
        fails(new Act() { public void run() throws IOException { Files.delete(a); } });
        System.out.println(Files.deleteIfExists(a));
        fails(new Act() { public void run() throws IOException { Files.delete(TOP); } });
        fails(new Act() { public void run() throws IOException { Files.createDirectory(TOP); } });
        fails(new Act() { public void run() throws IOException { Files.createFile(b); } });
        fails(new Act() { public void run() throws IOException { Files.newInputStream(a); } });
        fails(new Act() { public void run() throws IOException { Files.newOutputStream(TOP.resolve("no/such")); } });
        fails(new Act() { public void run() throws IOException { Files.newDirectoryStream(a); } });
        fails(new Act() { public void run() throws IOException { Files.size(a); } });
        System.out.println(Files.isSameFile(b, TOP.resolve("uno/../b.txt")) + " " + Files.isSameFile(b, TOP.resolve("w")) + " " + b.toRealPath().equals(TOP.resolve("./uno/../b.txt").toRealPath()) + " " + b.toRealPath().isAbsolute());
        BasicFileAttributes at = Files.readAttributes(b, BasicFileAttributes.class);
        System.out.println(at.size() + " " + at.isRegularFile() + at.isDirectory() + at.isSymbolicLink() + " " + (at.lastModifiedTime().toMillis() > 0));
        System.out.println(Files.getAttribute(b, "size") + " " + Files.readAttributes(TOP, "isDirectory"));
        Path t = Files.createTempFile(TOP, "x", ".y"), d = Files.createTempDirectory(TOP, "z");
        System.out.println(Files.size(t) + " " + Files.isDirectory(d));
        Files.delete(t); Files.delete(d);
        System.out.println(TOP.toFile().getName() + " " + slashes(new File("top/uno").toPath()));
    }

    static void folders() throws IOException {
        List<String> seen = new ArrayList<>();
        try (DirectoryStream<Path> s = Files.newDirectoryStream(TOP, "*.{txt,none}")) { for (Path p : s) seen.add(slashes(p)); }
        System.out.println(seen);
        seen.clear();
        try (DirectoryStream<Path> s = Files.newDirectoryStream(TOP)) { for (Path p : s) seen.add(slashes(p)); }
        Collections.sort(seen);
        System.out.println(seen);
        seen.clear();
        for (int i = 0; i < 30; ++i) Files.createFile(TOP.resolve("uno/two/f" + i));
        Files.walkFileTree(TOP, new SimpleFileVisitor<Path>() {
            public FileVisitResult visitFile(Path p, BasicFileAttributes a) { seen.add(slashes(p) + " " + a.isRegularFile()); return FileVisitResult.CONTINUE; }
            public FileVisitResult postVisitDirectory(Path p, IOException e) { seen.add(slashes(p) + "/"); return FileVisitResult.CONTINUE; }
        });
        Collections.sort(seen);
        System.out.println(seen);
        Files.walkFileTree(TOP, new SimpleFileVisitor<Path>() {         // deletes what it walks through
            public FileVisitResult visitFile(Path p, BasicFileAttributes a) throws IOException { Files.delete(p); return FileVisitResult.CONTINUE; }
            public FileVisitResult postVisitDirectory(Path p, IOException e) throws IOException { Files.delete(p); return FileVisitResult.CONTINUE; }
        });
        System.out.println(Files.exists(TOP));
    }

    static String text(ByteBuffer b) { b.flip(); byte[] a = new byte[b.remaining()]; b.get(a); return new String(a, StandardCharsets.US_ASCII); }
    static void channels() throws IOException {
        Path p = Paths.get("channel.bin"), q = Paths.get("other.bin");
        try (FileChannel c = FileChannel.open(p, StandardOpenOption.CREATE, StandardOpenOption.READ, StandardOpenOption.WRITE)) {
            System.out.println(c.write(ByteBuffer.wrap("0123456789".getBytes())) + " " + c.position() + " " + c.size());
            ByteBuffer b = ByteBuffer.allocate(4), direct = ByteBuffer.allocateDirect(5);
            System.out.println(c.read(b, 3) + " " + text(b) + " " + c.position());
            c.position(1);
            System.out.println(c.read(direct) + " " + text(direct) + " " + c.position());
            System.out.println(c.write(ByteBuffer.wrap("XY".getBytes()), 12) + " " + c.size() + " " + c.position());
            ByteBuffer[] two = {ByteBuffer.allocate(3), ByteBuffer.allocateDirect(4)};
            c.position(0);
            System.out.println(c.read(two) + " " + text(two[0]) + " " + text(two[1]));
            two[0].rewind(); two[1].rewind();
            System.out.println(c.write(two) + " " + c.position() + " " + c.size());
            c.truncate(6);
            System.out.println(c.size() + " " + c.position() + " " + c.read(ByteBuffer.allocate(1)));
            c.truncate(100); c.force(true);
            try (FileLock l = c.lock()) { System.out.println(l.isValid() + " " + l.isShared()); }
            try { c.position(-1); } catch (IllegalArgumentException e) { System.out.println("negative"); }
            try (FileChannel d = new FileOutputStream(q.toFile()).getChannel()) {
                System.out.println(c.transferTo(1, 100, d) + " " + d.size() + " " + c.position());
                System.out.println(d.transferFrom(c, 5, 6) + " " + d.size());
                fails(new Act() { public void run() throws IOException { d.read(ByteBuffer.allocate(1), -0); } });
            } catch (NonReadableChannelException e) { System.out.println("not readable"); }
            System.out.println(new String(Files.readAllBytes(q), StandardCharsets.US_ASCII));
            MappedByteBuffer m = c.map(FileChannel.MapMode.READ_ONLY, 2, 3);
            System.out.println(m.remaining() + " " + (char) m.get(0) + (char) m.get(2) + " " + m.isReadOnly());
        }
        try (FileChannel c = new RandomAccessFile("numbers.bin", "rw").getChannel()) {
            ByteBuffer b = ByteBuffer.allocateDirect(4000);
            for (int i = 0; i < 1000; ++i) b.putInt(i * 77);
            b.flip(); c.write(b); c.position(0); b.clear(); c.read(b); b.flip();
            int[] all = new int[1000]; b.asIntBuffer().get(all);
            b.order(ByteOrder.LITTLE_ENDIAN);
            System.out.println(all[999] + " " + Integer.toHexString(b.getInt(8)) + " " + c.size());
        }
        fails(new Act() { public void run() throws IOException { FileChannel.open(Paths.get("none"), StandardOpenOption.READ); } });
        fails(new Act() { public void run() throws IOException { FileChannel.open(p, StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE); } });
        try (FileChannel c = FileChannel.open(p, StandardOpenOption.READ)) { c.write(ByteBuffer.allocate(1)); } catch (NonWritableChannelException e) { System.out.println("not writable"); }
        FileChannel c = FileChannel.open(p, StandardOpenOption.DELETE_ON_CLOSE, StandardOpenOption.WRITE); c.close(); c.close();
        System.out.println(Files.exists(p));
        try { c.size(); } catch (ClosedChannelException e) { System.out.println("closed"); }
    }
    public static void main(String[] args) throws IOException { files(); folders(); channels(); }
}
