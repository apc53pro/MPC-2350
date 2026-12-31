import java.util.concurrent.*;
import java.util.concurrent.atomic.*;
public class Threads {
    static int counter; static final Object lock = new Object();
    static class Queue { final int[] items = new int[10]; int head, count; synchronized void put(int v) throws InterruptedException { while (count == 10) wait(); items[(head + count++) % 10] = v; notifyAll(); } synchronized int take() throws InterruptedException { while (count == 0) wait(); int v = items[head]; head = (head + 1) % 10; --count; notifyAll(); return v; } }
    static synchronized void failing() { throw new IllegalStateException("left"); }
    static boolean free(final Object o) throws Exception { final boolean[] got = {false}; Thread t = new Thread() { public void run() { synchronized (o) { got[0] = true; } } }; t.start(); t.join(2000); return got[0]; }
    public static void main(String[] args) throws Exception {
        Thread[] adders = new Thread[8];
        for (int i = 0; i < 8; ++i) { adders[i] = new Thread(new Runnable() { public void run() { for (int k = 0; k < 10000; ++k) synchronized (lock) { ++counter; } } }, "adder" + i); adders[i].start(); }
        for (Thread t : adders) t.join(); System.out.println(counter + " " + adders[3].getName() + " " + adders[3].isAlive() + " " + adders[3].getState());
        final Queue q = new Queue(); final long[] sum = {0};
        Thread producer = new Thread() { public void run() { try { for (int i = 1; i <= 10000; ++i) q.put(i); } catch (InterruptedException e) { System.out.println("?"); } } }, consumer = new Thread() { public void run() { try { for (int i = 1; i <= 10000; ++i) sum[0] += q.take(); } catch (InterruptedException e) { System.out.println("?"); } } };
        consumer.start(); producer.start(); producer.join(); consumer.join(); System.out.println(sum[0]);
        try { failing(); } catch (IllegalStateException e) { System.out.println(e.getMessage() + " " + free(Threads.class)); }
        try { synchronized (lock) { throw new RuntimeException("block"); } } catch (RuntimeException e) { System.out.println(e.getMessage() + " " + free(lock)); }
        Thread sleeper = new Thread() { public void run() { try { Thread.sleep(60000); System.out.println("slept"); } catch (InterruptedException e) { System.out.println("interrupted " + isInterrupted()); } } };
        sleeper.start(); Thread.sleep(30); sleeper.interrupt(); sleeper.join();
        Thread waiter = new Thread() { public void run() { synchronized (lock) { try { lock.wait(); System.out.println("notified"); } catch (InterruptedException e) { System.out.println("wait interrupted " + Thread.holdsLock(lock)); } } } };
        waiter.start(); Thread.sleep(30); waiter.interrupt(); waiter.join();
        long before = System.nanoTime(); synchronized (lock) { lock.wait(50); } long spent = (System.nanoTime() - before) / 1000000; System.out.println(spent >= 45 && spent < 5000 ? "timed" : "wrong time " + spent);
        try { lock.wait(); } catch (IllegalMonitorStateException e) { System.out.println("not owner " + e.getMessage()); } try { lock.notify(); } catch (IllegalMonitorStateException e) { System.out.println("not owner"); }
        final AtomicInteger order = new AtomicInteger(); final Object gate = new Object(); Thread[] many = new Thread[5];
        for (int i = 0; i < 5; ++i) { final int n = i; many[i] = new Thread() { public void run() { synchronized (gate) { order.incrementAndGet(); try { synchronized (gate) { gate.wait(); } } catch (InterruptedException e) { } order.addAndGet(10); } } }; many[i].start(); }
        while (order.get() < 5) Thread.sleep(1); synchronized (gate) { gate.notify(); } Thread.sleep(20); System.out.println(order.get()); synchronized (gate) { gate.notifyAll(); } for (Thread t : many) t.join(); System.out.println(order.get());
        ExecutorService pool = Executors.newFixedThreadPool(3); Future<Integer> f = pool.submit(new Callable<Integer>() { public Integer call() { return 42; } }); System.out.println(f.get()); pool.shutdown(); System.out.println(pool.awaitTermination(5, TimeUnit.SECONDS));
        final CountDownLatch latch = new CountDownLatch(2); for (int i = 0; i < 2; ++i) new Thread((Runnable) null) { public void run() { latch.countDown(); } }.start(); latch.await(); System.out.println(latch.getCount());
        Thread bad = new Thread("bad") { public void run() { throw new RuntimeException("in thread"); } }; bad.setUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() { public void uncaughtException(Thread t, Throwable e) { System.out.println(t.getName() + ": " + e.getMessage()); } }); bad.start(); bad.join();
        ThreadLocal<String> local = new ThreadLocal<String>() { protected String initialValue() { return "first"; } }; local.set("mine"); System.out.println(local.get());
        Thread daemon = new Thread() { public void run() { for (;;) try { Thread.sleep(1000); } catch (InterruptedException e) { } } }; daemon.setDaemon(true); daemon.start();
        new Thread() { public void run() { try { Thread.sleep(50); } catch (InterruptedException e) { } System.out.println("last"); } }.start();
        System.out.println("main ends");
    }
}
