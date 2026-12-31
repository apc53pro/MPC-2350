import java.util.concurrent.locks.LockSupport;
/** With a clock a thousand times slower. Waiting is not slower as long as nobody computes; while somebody does, no sleeper wakes early. */
public class Sleepers {
    static volatile boolean awake;
    public static void main(String[] args) throws Exception {
        Object o = new Object();
        long start = System.nanoTime(), date = System.currentTimeMillis();
        Thread.sleep(200);
        long a = System.nanoTime();
        synchronized (o) { o.wait(200); }
        long b = System.nanoTime();
        LockSupport.parkNanos(200_000_000);
        long c = System.nanoTime();
        System.out.println((a - start >= 200_000_000) + " " + (b - a >= 200_000_000) + " " + (c - b >= 200_000_000) + " " + (c - start < 700_000_000) + " " + (Math.abs((c - start) / 1000000 - (System.currentTimeMillis() - date)) < 3));
        Thread t = new Thread(() -> { try { Thread.sleep(1000); } catch (InterruptedException e) { } awake = true; });
        t.start();
        Thread.sleep(1);                                // it sleeps now
        long before = System.nanoTime();
        int n = 0, times = Integer.parseInt(args[0]);
        for (int i = 0; i < times; i++) n += i * n + i;
        long after = System.nanoTime();
        System.out.println(awake + " " + (after - before < 5_000_000) + (n == 1 ? "" : " ") + (after >= before));
        t.join();
        System.out.println(awake + " " + (System.nanoTime() - before >= 990_000_000));
    }
}
