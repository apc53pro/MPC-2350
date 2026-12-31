import java.lang.invoke.*;

// Stack traces through method handles: none of the library's helper methods in between may show.
public class HandleTrace {
    static int bang(int i) { throw new IllegalStateException("bang " + i); }
    int inside(long v) { return bang((int) v); }
    static boolean test(int i) { return i > 0; }
    static int caught(IllegalStateException e, int i) { throw new RuntimeException("again", e); }
    interface Face { int run(int v); }
    static int where(int i) {
        for (StackTraceElement e : Thread.currentThread().getStackTrace()) if (!e.getClassName().equals("java.lang.Thread")) System.out.println("  " + e);
        return i;
    }
    static void show(String what, MethodHandle h, Object... args) {
        System.out.println(what);
        try { h.invokeWithArguments(args); } catch (Throwable e) { e.printStackTrace(System.out); }
    }
    public static void main(String[] args) throws Throwable {
        MethodHandles.Lookup l = MethodHandles.lookup();
        MethodType type = MethodType.methodType(int.class, int.class);
        MethodHandle bang = l.findStatic(HandleTrace.class, "bang", type), where = l.findStatic(HandleTrace.class, "where", type);
        try { int v = (int) bang.invokeExact(1); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        try { Object v = bang.invoke((short) 2); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        try { int v = (int) MethodHandles.insertArguments(bang, 0, 3).invokeExact(); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        try { int v = (int) l.findVirtual(HandleTrace.class, "inside", MethodType.methodType(int.class, long.class)).bindTo(new HandleTrace()).invokeExact(4L); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        MethodHandle guard = MethodHandles.guardWithTest(l.findStatic(HandleTrace.class, "test", MethodType.methodType(boolean.class, int.class)), bang, where);
        try { int v = (int) guard.invokeExact(5); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        int six = (int) guard.invokeExact(-6);
        try { int v = (int) MethodHandles.catchException(bang, IllegalStateException.class, l.findStatic(HandleTrace.class, "caught", MethodType.methodType(int.class, IllegalStateException.class, int.class))).invokeExact(7); } catch (RuntimeException e) { e.printStackTrace(System.out); }
        try { int v = (int) new MutableCallSite(bang).dynamicInvoker().invokeExact(8); } catch (IllegalStateException e) { e.printStackTrace(System.out); }
        try { MethodHandleProxies.asInterfaceInstance(Face.class, bang).run(9); } catch (IllegalStateException e) { System.out.println(e.getStackTrace()[0] + " " + e.getStackTrace()[e.getStackTrace().length - 1]); }
        show("with arguments", bang, 10);
        try { bang.invokeExact("wrong"); } catch (WrongMethodTypeException e) { System.out.println(e); }
        ((MethodHandle) null).invokeExact();
    }
}
