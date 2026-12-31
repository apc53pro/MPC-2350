import java.io.*;
import java.net.*;
import java.util.*;

/** Class loaders and what they find: resources, services, bundles, packages. */
public class Loaders {
    public interface Service { String name(); }
    public static class One implements Service { public String name() { return "one"; } }
    public static class Two implements Service { public String name() { return "two"; } }
    static class Own extends ClassLoader {
        final Map<String, byte[]> classes = new HashMap<>();
        final List<String> asked = new ArrayList<>();
        Own(ClassLoader parent) { super(parent); }
        Class<?> make(String name, byte[] b, int n) { return defineClass(name, b, 0, n); }
        @Override protected Class<?> findClass(String name) throws ClassNotFoundException {
            asked.add(name);
            byte[] b = classes.get(name);
            if (b == null) throw new ClassNotFoundException("own: " + name);
            return defineClass(name, b, 0, b.length);
        }
    }
    static String text(InputStream in) throws IOException { try (Scanner s = new Scanner(in, "UTF-8").useDelimiter("\\A")) { return s.next().trim(); } }
    static String last(Object url) { String s = url.toString(); return s.substring(s.lastIndexOf('/', s.length() - 2) + 1); }
    static File folder() throws Exception { return new File(Loaders.class.getProtectionDomain().getCodeSource().getLocation().toURI()); }

    static void loaders() throws Exception {
        ClassLoader mine = Loaders.class.getClassLoader(), system = ClassLoader.getSystemClassLoader();
        System.out.println((mine != null) + " " + (mine == system) + " " + (Thread.currentThread().getContextClassLoader() == mine) + " " + (mine instanceof URLClassLoader) + " " + (new Loaders[0].getClass().getClassLoader() == mine));
        int n = 0;
        for (ClassLoader l = mine; l != null; l = l.getParent()) if (++n > 5) break;
        System.out.println((n <= 5) + " " + String.class.getClassLoader() + " " + int.class.getClassLoader() + " " + int[].class.getClassLoader());
        System.out.println((mine.loadClass("java.lang.String") == String.class) + " " + (mine.loadClass("Loaders$One") == One.class) + " " + (Class.forName("Loaders$Two", false, mine) == Two.class) + " " + (Class.forName("[LLoaders$One;") == One[].class));
        for (String s : new String[] {"no.Such", "java.util.NoSuch", "java/lang/String", "loaders", ""}) try { System.out.println(mine.loadClass(s)); } catch (ClassNotFoundException e) { System.out.println("CNFE " + e.getMessage()); } catch (NoClassDefFoundError e) { System.out.println("NCDFE " + e.getMessage()); }
        try { Class.forName("Loaders", true, null); } catch (ClassNotFoundException e) { System.out.println("CNFE " + e.getMessage()); }
        Thread t = new Thread() { @Override public void run() { System.out.println(getContextClassLoader() == ClassLoader.getSystemClassLoader()); } };
        t.start(); t.join();
        System.out.println(last(Loaders.class.getProtectionDomain().getCodeSource().getLocation()).endsWith("/") + " " + String.class.getProtectionDomain().getCodeSource() + " " + folder().isDirectory());
    }

    static void resources() throws Exception {
        URL u = Loaders.class.getResource("/data/both.txt");
        System.out.println(u.getProtocol() + " " + last(u) + " " + text(u.openStream()) + " " + (Loaders.class.getResource("data/both.txt").equals(u)));
        System.out.println(text(Loaders.class.getResourceAsStream("data/both.txt")) + " " + Loaders.class.getResource("/data/none") + " " + Loaders.class.getResourceAsStream("none") + " " + ClassLoader.getSystemResource("Loaders.class").getProtocol());
        DataInputStream in = new DataInputStream(String.class.getResourceAsStream("String.class"));
        System.out.println(Integer.toHexString(in.readInt()) + " " + String.class.getResource("String.class").getProtocol() + " " + (ClassLoader.getSystemResourceAsStream("java/lang/Object.class") != null));
        try (URLClassLoader l = new URLClassLoader(new URL[] {new File(folder(), "small.jar").toURI().toURL()})) {
            System.out.println(text(l.getResourceAsStream("both.txt")) + " " + l.getResource("both.txt").getProtocol() + " " + last(l.findResource("small/Main.class")));
            int n = 0;
            for (URL v : Collections.list(l.getResources("both.txt"))) { ++n; System.out.println(last(v) + " " + text(v.openStream())); }
            URLConnection c = l.getResource("both.txt").openConnection();
            System.out.println(n + " " + c.getContentLength() + " " + ((JarURLConnection) c).getJarEntry().getName() + " " + ((JarURLConnection) c).getMainAttributes().getValue("Main-Class"));
        }
    }

    static void services() {
        for (Service s : ServiceLoader.load(Service.class)) System.out.println(s.name() + " " + s.getClass().getName());
        System.out.println(ServiceLoader.load(Runnable.class).iterator().hasNext());
        for (Locale l : new Locale[] {Locale.US, new Locale("pt", "BR"), Locale.GERMANY, new Locale("pt")}) { ResourceBundle b = ResourceBundle.getBundle("data.Words", l); System.out.println(b.getString("word") + " " + b.getString("only") + " " + b.getLocale()); }
        try { ResourceBundle.getBundle("data.None"); } catch (MissingResourceException e) { System.out.println(e.getMessage()); }
    }

    static void apart() throws Exception {
        URL[] urls = {new File(folder(), "small.jar").toURI().toURL()};
        URLClassLoader a = new URLClassLoader(urls), b = new URLClassLoader(urls, null);
        Class<?> x = a.loadClass("small.Main"), y = Class.forName("small.Main", true, b);
        x.getField("count").setInt(null, 5);
        System.out.println((x == y) + " " + y.getField("count").getInt(null) + " " + (x.getClassLoader() == a) + " " + (x == a.loadClass("small.Main")) + " " + last(x.getProtectionDomain().getCodeSource().getLocation()));
        Package p = x.getPackage();
        System.out.println(p.getName() + " " + p.getImplementationTitle() + " " + p.getImplementationVersion() + " " + p.isSealed());
        try { b.loadClass("Loaders"); } catch (ClassNotFoundException e) { System.out.println(e.getMessage()); }
        System.out.println(a.loadClass("Loaders") == Loaders.class);
        Class<?> h = b.loadClass("other.Helper");
        System.out.println(h.getMethod("name").invoke(h.newInstance()) + " " + last(h.getProtectionDomain().getCodeSource().getLocation()));
        a.close(); b.close();
        try { a.loadClass("extra.Extra"); } catch (ClassNotFoundException e) { System.out.println("closed " + e.getMessage()); }

        Own own = new Own(null);
        byte[] one = new byte[10000];
        int n = 0;
        try (InputStream in = Loaders.class.getResourceAsStream("Loaders$One.class")) { for (int k; (k = in.read(one, n, one.length - n)) > 0; ) n += k; }
        own.classes.put("Loaders$One", Arrays.copyOf(one, n));
        try { own.loadClass("Loaders$One"); } catch (NoClassDefFoundError e) { System.out.println(e.getMessage() + " " + e.getCause().getMessage() + " " + own.asked); }
        Own child = new Own(Loaders.class.getClassLoader());
        Class<?> c = child.make("Loaders$One", one, n);
        System.out.println((c == One.class) + " " + (c.getClassLoader() == child) + " " + (c.newInstance() instanceof Service) + " " + (c.newInstance() instanceof One) + " " + child.asked + " " + c.getPackage());
        try { child.make("Loaders$One", one, n); } catch (LinkageError e) { System.out.println(e.getClass().getName()); }
        child.setDefaultAssertionStatus(true);
        System.out.println(c.desiredAssertionStatus() + " " + One.class.desiredAssertionStatus());

        java.lang.reflect.Method add = URLClassLoader.class.getDeclaredMethod("addURL", URL.class);
        add.setAccessible(true);
        add.invoke(ClassLoader.getSystemClassLoader(), urls[0]);
        Class<?> z = Class.forName("small.Main");
        System.out.println(z.getClassLoader() == ClassLoader.getSystemClassLoader());
        System.out.println(Collections.list(ClassLoader.getSystemResources("both.txt")).size() + " " + ((URLClassLoader) ClassLoader.getSystemClassLoader()).getURLs().length);
    }

    static void packages() throws Exception {
        System.out.println(Loaders.class.getPackage() + " " + String.class.getPackage().getName() + " " + String.class.getPackage().getSpecificationVersion() + " " + int.class.getPackage() + " " + Package.getPackage("no.such"));
        System.out.println(Package.getPackage("java.util").getName() + " " + (Package.getPackage("java.util") == Map.class.getPackage()));
        boolean lang = false;
        for (Package p : Package.getPackages()) lang |= p.getName().equals("java.lang");
        System.out.println(lang);
        System.out.println(java.text.Normalizer.normalize("\u00e4\ufb01", java.text.Normalizer.Form.NFKD).equals("a\u0308fi"));
    }
    public static void main(String[] args) throws Exception { loaders(); resources(); services(); apart(); packages(); }
}
