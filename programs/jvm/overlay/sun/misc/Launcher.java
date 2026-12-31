package sun.misc;

import java.io.File;
import java.io.IOException;
import java.net.MalformedURLException;
import java.net.URL;
import java.net.URLClassLoader;
import java.security.CodeSource;
import java.security.ProtectionDomain;
import java.security.cert.Certificate;
import java.util.HashMap;
import java.util.jar.JarFile;
import java.util.jar.Manifest;
import sun.net.www.ParseUtil;

/** Stands in for the desktop's launcher. The VM finds the program's classes by itself; this gives them their class loader, and that its resources, packages and places. */
public class Launcher {
    private static native void setLoader(ClassLoader loader);       // the VM's own search for the program's classes goes under this name
    private static native Class<?> find(String name);               // null if there is none
    private static native String placeOf(String packageName);       // the jar or folder of a class of the program in this package, null if there is none
    private static native String[] packages();                      // with a class of the program

    private static final class AppClassLoader extends URLClassLoader {
        private boolean filled, added;
        private String defining;                // its package is being made: definePackage asks getPackage first

        AppClassLoader() { super(new URL[0], null); }

        /** The class path as URLs: made at the first request for a resource, most programs have none. */
        private synchronized void fill() {
            if (filled) return;
            filled = true;
            for (URL u : urls(programPath)) super.addURL(u);
        }
        @Override protected Class<?> loadClass(String name, boolean resolve) throws ClassNotFoundException {
            Class<?> c = find(name);
            if (c != null) return c;
            synchronized (this) {
                if (added) return super.findClass(name);
            }
            throw new ClassNotFoundException(name);
        }
        @Override protected synchronized void addURL(URL url) {
            fill();
            added = true;
            super.addURL(url);
        }
        @Override public URL[] getURLs() { fill(); return super.getURLs(); }
        @Override public URL findResource(String name) { fill(); return super.findResource(name); }
        @Override public java.util.Enumeration<URL> findResources(String name) throws IOException { fill(); return super.findResources(name); }

        @Override protected Package getPackage(String name) {
            Package p = super.getPackage(name);
            String place = p == null ? placeOf(name) : null;
            if (place == null) return p;
            synchronized (this) {
                if ((p = super.getPackage(name)) != null || name.equals(defining)) return p;
                File f = new File(place);
                Manifest m = null;
                if (f.isFile()) try (JarFile j = new JarFile(f)) { m = j.getManifest(); } catch (IOException e) { }
                defining = name;
                try {
                    return m == null ? definePackage(name, null, null, null, null, null, null, null) : definePackage(name, m, getFileURL(f));
                } finally { defining = null; }
            }
        }
        @Override protected Package[] getPackages() {
            for (String s : packages()) getPackage(s);
            return super.getPackages();
        }
    }
    /** The library asks for it where no program runs. The VM finds the extensions' classes as the library's. */
    static class ExtClassLoader extends URLClassLoader {
        private static final ExtClassLoader only = new ExtClassLoader();
        private ExtClassLoader() { super(new URL[0], null); }
        public static ExtClassLoader getExtClassLoader() { return only; }
    }
    private static final class Library { static final URLClassPath PATH = new URLClassPath(urls(System.getProperty("sun.boot.class.path"))); }

    private static final String programPath = System.getProperty("java.class.path");
    private static final HashMap<String, ProtectionDomain> domains = new HashMap<>();
    private static final Launcher launcher = new Launcher();
    private final AppClassLoader loader = new AppClassLoader();

    public Launcher() {
        setLoader(loader);
        Thread.currentThread().setContextClassLoader(loader);
    }
    public static Launcher getLauncher() { return launcher; }
    public ClassLoader getClassLoader() { return loader; }
    public static URLClassPath getBootstrapClassPath() { return Library.PATH; }

    private static URL[] urls(String path) {
        String[] parts = path.isEmpty() ? new String[0] : path.split(File.pathSeparator);
        URL[] made = new URL[parts.length];
        for (int i = 0; i < made.length; ++i) made[i] = getFileURL(new File(parts[i].isEmpty() ? "." : parts[i]));
        return made;
    }
    static URL getFileURL(File file) {
        try { file = file.getCanonicalFile(); } catch (IOException e) { }
        try { return ParseUtil.fileToEncodedURL(file); } catch (MalformedURLException e) { throw new InternalError(e); }
    }
    /** For the VM: the protection domain of its classes from this jar or folder. */
    private static ProtectionDomain domain(String place) {
        synchronized (domains) {
            ProtectionDomain d = domains.get(place);
            if (d == null) domains.put(place, d = new ProtectionDomain(new CodeSource(getFileURL(new File(place)), (Certificate[]) null), null, launcher.loader, null));
            return d;
        }
    }
}
