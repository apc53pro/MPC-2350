import java.io.File;
import java.lang.reflect.*;
import java.util.*;
import java.util.zip.CRC32;

/**
 * Makes a world with the classes of Minecraft 1.0, from the user's own jar, and prints a checksum of everything in each chunk.
 * With ticks the game's dice and hash tables are replaced by ones that behave the same way every time.
 * Arguments: radius in chunks, world ticks, and a folder to save it in and load it from again (optional).
 * The names are those in the jar: ry World, zx Chunk, ia Entity, vi EntityPlayer, zb a player without a keyboard, up NibbleArray, yw WorldSettings, bi a save handler that keeps nothing, adg the one for region files.
 */
public class MakeWorld {
    public static class Dice extends Random {
        static long next;
        public Dice() { super(++next); }
        public Dice(long seed) { super(seed); }
    }
    // Java 8 orders colliding keys by identityHashCode, which is another number in every JVM.
    public static class Table extends LinkedHashMap<Object, Object> { public Table() {} public Table(int n) { super(n); } public Table(Map<?, ?> m) { super(m); } }
    public static class Group extends LinkedHashSet<Object> { public Group() {} public Group(int n) { super(n); } public Group(Collection<?> c) { super(c); } }
    static final String[][] INSTEAD = {{"java/util/Random", "MakeWorld$Dice"}, {"java/util/HashMap", "MakeWorld$Table"}, {"java/util/HashSet", "MakeWorld$Group"}};
    /** The game's classes with these names changed in their lists of constants. Real Java needs -noverify for it. */
    static class Game extends java.net.URLClassLoader {
        Game(String jar) throws Exception { super(new java.net.URL[] {new File(jar).toURI().toURL()}, MakeWorld.class.getClassLoader()); }
        @Override protected Class<?> findClass(String name) throws ClassNotFoundException {
            try {
                java.util.jar.JarFile jar = ((java.net.JarURLConnection) findResource(name.replace('.', '/') + ".class").openConnection()).getJarFile();
                java.util.zip.ZipEntry e = jar.getEntry(name.replace('.', '/') + ".class");
                byte[] b = new byte[(int) e.getSize()];
                java.io.DataInputStream in = new java.io.DataInputStream(jar.getInputStream(e));
                in.readFully(b);
                java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
                for (int i = 0; i < b.length; i++) {
                    String to = null;
                    for (int k = 0; k < INSTEAD.length && b[i] == 1; k++) {
                        int n = INSTEAD[k][0].length();
                        if (i + 3 + n <= b.length && b[i + 1] == 0 && b[i + 2] == n && new String(b, i + 3, n, "ISO-8859-1").equals(INSTEAD[k][0])) { to = INSTEAD[k][1]; i += 2 + n; break; }
                    }
                    if (to == null) { o.write(b[i]); continue; }
                    o.write(1); o.write(0); o.write(to.length()); o.write(to.getBytes("ISO-8859-1"));
                }
                return defineClass(name, o.toByteArray(), 0, o.size());
            } catch (java.io.IOException x) { throw new ClassNotFoundException(name, x); }
        }
    }
    static ClassLoader game = MakeWorld.class.getClassLoader();
    static Class<?> type(String name) throws Exception { return Class.forName(name, true, game); }

    static Object get(Object o, String name) throws Exception {
        for (Class<?> c = o.getClass(); ; c = c.getSuperclass()) {
            try { Field f = c.getDeclaredField(name); f.setAccessible(true); return f.get(o); } catch (NoSuchFieldException e) { if (c == Object.class) throw e; }
        }
    }
    static Object make(String name, Class<?>[] types, Object... args) throws Exception { Constructor<?> c = type(name).getDeclaredConstructor(types); c.setAccessible(true); return c.newInstance(args); }
    static Object call(Object o, String name, Class<?>[] types, Object... args) throws Exception { return o.getClass().getMethod(name, types).invoke(o, args); }
    static final Class<?>[] NONE = {};

    static Object world(Object saver) throws Exception {
        Class<?> settings = type("yw");
        Object s = make("yw", new Class<?>[] {long.class, int.class, boolean.class, boolean.class}, 12345L, 0, true, false);
        Object w = make("ry", new Class<?>[] {type("nh"), String.class, settings}, saver, "x", s);
        ((Random) get(w, "w")).setSeed(1);          // the game takes the time for these two
        Field step = w.getClass().getDeclaredField("l");
        step.setAccessible(true);
        step.setInt(w, 1);
        return w;
    }
    static long crc(byte[] b) { CRC32 c = new CRC32(); c.update(b); return c.getValue(); }
    /** Without one the game puts away every chunk at once. */
    static void player(Object w) throws Exception {
        Object p = make("zb", new Class<?>[] {w.getClass(), String.class}, w, "");
        double y = (Integer) call(w, "d", new Class<?>[] {int.class, int.class}, 8, 8) + 1;
        type("ia").getMethod("c", double.class, double.class, double.class, float.class, float.class).invoke(p, 8.5, y, 8.5, 0f, 0f);
        call(w, "a", new Class<?>[] {type("vi")}, p);
    }
    static void chunks(Object w, int radius) throws Exception {
        Method chunk = w.getClass().getMethod("c", int.class, int.class);
        for (int x = -radius; x <= radius; x++) for (int z = -radius; z <= radius; z++) chunk.invoke(w, x, z);
        for (int x = -radius; x <= radius; x++) for (int z = -radius; z <= radius; z++) {
            Object c = chunk.invoke(w, x, z);
            StringBuilder s = new StringBuilder("chunk " + x + " " + z + ":");
            s.append(' ').append(Long.toHexString(crc((byte[]) get(c, "b"))));
            for (String n : new String[] {"g", "h", "i"}) s.append(' ').append(Long.toHexString(crc((byte[]) get(get(c, n), "a"))));
            s.append(' ').append(Long.toHexString(crc((byte[]) get(c, "j")))).append(' ').append(get(c, "p"));
            List<String> list = new ArrayList<String>();
            for (Object tile : ((Map<?, ?>) get(c, "n")).values()) list.add(tile.getClass().getName());
            for (Object some : (Object[]) get(c, "o")) for (Object e : (List<?>) some) list.add(e.getClass().getName() + "@" + Math.floor((Double) get(e, "s")) + "," + Math.floor((Double) get(e, "u")));
            Collections.sort(list);
            System.out.println(s.append(' ').append(list));
        }
    }
    public static void main(String[] a) throws Exception {
        run(a);
        System.exit(0);                             // the game's thread that writes files never ends
    }
    static void run(String[] a) throws Exception {
        int radius = Integer.parseInt(a[0]), ticks = Integer.parseInt(a[1]);
        if (ticks > 0) {
            game = new Game(System.getProperty("game"));
            Class<?> holder = Class.forName("java.lang.Math$RandomNumberGeneratorHolder");
            Field f = holder.getDeclaredField("randomNumberGenerator");
            f.setAccessible(true);
            ((Random) f.get(null)).setSeed(1);
        }
        long t = System.nanoTime();
        Object format = a.length > 2 ? make("adg", new Class<?>[] {File.class}, new File(a[2])) : null;
        Object w = world(format == null ? make("bi", NONE) : call(format, "a", new Class<?>[] {String.class, boolean.class}, "world", false));
        System.err.println("world: " + (System.nanoTime() - t) / 1000000 + " ms"); t = System.nanoTime();
        chunks(w, radius);
        System.err.println("chunks: " + (System.nanoTime() - t) / 1000000 + " ms"); t = System.nanoTime();
        if (ticks > 0) player(w);
        for (int i = 0; i < ticks; i++) { call(w, "c", NONE); call(w, "m", NONE); }
        if (ticks > 0) { System.out.println("after " + ticks + " ticks"); chunks(w, radius); System.err.println("ticks: " + (System.nanoTime() - t) / 1000000 + " ms"); }
        if (format == null) return;
        t = System.nanoTime();
        call(w, "a", new Class<?>[] {boolean.class, type("rz")}, true, null);
        Object io = null;
        for (Field f : type("ll").getDeclaredFields()) if (f.getType().getName().equals("ll")) { f.setAccessible(true); io = f.get(null); }
        call(io, "a", NONE);                        // waits for the thread that writes
        System.err.println("saved: " + (System.nanoTime() - t) / 1000000 + " ms"); t = System.nanoTime();
        System.out.println("loaded");
        chunks(world(call(format, "a", new Class<?>[] {String.class, boolean.class}, "world", false)), radius);
        System.err.println("loaded: " + (System.nanoTime() - t) / 1000000 + " ms");
    }
}
