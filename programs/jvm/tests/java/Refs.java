// settings: -Xmx32m
// reference: -Xmx64m
import java.lang.ref.*;
import java.util.*;
/** References to objects that hold references themselves, and two collections in a row. */
public class Refs {
    static class Big { WeakReference<Object> w = new WeakReference<Object>(new Object[3]); PhantomReference<Object> p = new PhantomReference<Object>(new Object[5], new ReferenceQueue<Object>()); byte[] pad = new byte[64]; }
    static class Ends { WeakReference<Object> w = new WeakReference<Object>(new Object[3]); static int count; protected void finalize() { synchronized (Ends.class) { ++count; } } }
    static ReferenceQueue<Object> q = new ReferenceQueue<Object>();
    static Set<Reference<?>> refs = new HashSet<Reference<?>>();
    static void fill(int n) { for (int i = 0; i < n; ++i) refs.add(new PhantomReference<Object>(new Big(), q)); }
    static int take(int most) throws Exception { int n = 0; for (Reference<?> r; n < most && (r = q.remove(3000)) != null; ++n) { r.clear(); refs.remove(r); } return n; }
    static void pairs() { for (int i = 0; i < 100; ++i) { refs.add(new WeakReference<Object>(new Object[1], q)); refs.add(new PhantomReference<Object>(new Object[1], q)); new Ends(); } }
    static int use(int n) { int[] a = {n, n, n, n, n}; return n == 0 ? 0 : a[1] - n + use(n - 1); }
    static void full() { List<byte[]> l = new ArrayList<byte[]>(); try { for (;;) l.add(new byte[1 << 20]); } catch (OutOfMemoryError e) { } }
    public static void main(String[] args) throws Exception {
        for (int round = 0; round < 4; ++round) {
            fill(200); use(50); System.gc();
            System.out.println("enqueued " + take(200) + " left " + refs.size());
            Object[] junk = new Object[2000]; for (int i = 0; i < junk.length; ++i) junk[i] = new Object[]{i, "s" + i, new int[i % 20]};
            System.gc();
            long sum = 0; for (Object o : junk) { Object[] x = (Object[]) o; sum += (Integer) x[0] + ((String) x[1]).length() + ((int[]) x[2]).length; for (int v : (int[]) x[2]) if (v != 0) System.out.println("damaged"); }
            System.out.println(sum);
        }
        pairs(); use(50); full(); full();
        System.out.println("pairs " + take(200) + " left " + refs.size());
        for (int i = 0; i < 100; ++i) { synchronized (Ends.class) { if (Ends.count == 100) break; } System.gc(); Thread.sleep(20); }
        System.out.println("ended " + Ends.count);
    }
}
