// settings: -Xclock=10
import java.util.concurrent.locks.LockSupport;
/** Each way to wait takes as long as it should, by both clocks of the program. With -Xclock=10 only computing takes less of the program's time. */
public class Clocks {
    interface Way { void go() throws Exception; }
    static void see(String name, Way w) throws Exception {
        long nanos = System.nanoTime(), millis = System.currentTimeMillis();
        w.go();
        long a = (System.nanoTime() - nanos) / 1000000, b = System.currentTimeMillis() - millis;
        System.out.println(name + (a >= 99 && a < 900 && b >= 98 && b < 900 && Math.abs(a - b) < 50 ? " right" : " wrong " + a + " " + b));
    }
    public static void main(String[] args) throws Exception {
        Object o = new Object();
        see("sleep", () -> Thread.sleep(100));
        see("wait", () -> { synchronized (o) { o.wait(100); } });
        see("park", () -> LockSupport.parkNanos(100_000_000));
        see("until", () -> LockSupport.parkUntil(System.currentTimeMillis() + 100));
        see("join", () -> { Thread t = new Thread(() -> { try { Thread.sleep(5000); } catch (InterruptedException e) { } }); t.start(); t.join(100); t.interrupt(); });
    }
}
