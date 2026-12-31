import jdk.internal.org.objectweb.asm.*;
/** What a class loader's own exception looks like to the program. */
public class Causes {
    static byte[] user() {
        ClassWriter w = new ClassWriter(0); w.visit(49, 1, "User", null, "java/lang/Object", null);
        MethodVisitor m = w.visitMethod(9, "run", "()V", null, null); m.visitCode(); m.visitFieldInsn(178, "pack/Gone", "x", "I"); m.visitInsn(87); m.visitInsn(177); m.visitMaxs(1, 0); m.visitEnd(); w.visitEnd(); return w.toByteArray();
    }
    static class L extends ClassLoader {
        L() { super(Causes.class.getClassLoader()); }
        protected Class<?> loadClass(String n, boolean r) throws ClassNotFoundException {
            if (n.equals("User")) { Class<?> c = findLoadedClass(n); byte[] b = user(); return c != null ? c : defineClass(n, b, 0, b.length); }
            if (n.equals("pack.Gone")) throw new ClassNotFoundException("my own text");
            if (n.equals("Nothing")) return null;
            if (n.equals("Breaks")) throw new IllegalStateException("broken");
            return super.loadClass(n, r);
        }
    }
    static void name(String n, ClassLoader l) { try { System.out.println(n + " " + (l == null ? Class.forName(n) : Class.forName(n, true, l))); } catch (Throwable e) { System.out.println(n + " " + e + " / " + e.getCause()); } }
    public static void main(String[] args) throws Exception {
        L l = new L(); Class<?> c = Class.forName("User", true, l);
        try { c.getMethod("run").invoke(null); } catch (Throwable e) { System.out.println(e.getCause() + " / " + e.getCause().getCause()); }
        for (String n : new String[]{"pack.Gone", "Nothing", "Breaks", "[Lpack.Gone;", "Causes", "[[LCauses;"}) name(n, l);
        for (String n : new String[]{"Nope", "", "[", "[I", "[Ljava.lang.String;", "[LNope;", "[[LNope;", "int", "java/lang/String", "[V", "L", "[Lint;"}) name(n, null);
        try { Class.forName("[Ljava.lang.String"); } catch (ClassNotFoundException e) { System.out.println("no class"); }
    }
}
