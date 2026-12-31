/** An allocation-free wait in a nested call must give the other thread a turn.
 *  Keep the young object on the worker's Java stack while the main thread
 *  collects and compiles other methods into a deliberately tiny cache. */
public class Turns extends Thread {
    static volatile int stage;
    static int answer;
    int value;
    static int await(int n, Turns token) {
        while (stage < n) {}
        return token.value;
    }
    static int nested(int depth, int n, Turns token) {
        if (depth == 0) {
            stage = n - 1;
            return await(n, token);
        }
        return nested(depth - 1, n, token) * 31 + token.value;
    }
    public void run() {
        for (int n = 2; n <= 120; n += 2) {
            Turns token = new Turns();
            token.value = n;
            answer ^= nested(4, n, token);
        }
    }
    public static void main(String[] args) throws Exception {
        Turns worker = new Turns();
        worker.start();
        int sum = 0;
        for (int n = 2; n <= 120; n += 2) {
            while (stage < n - 1) {}
            sum ^= Loops.calls(200) + Loops.ints(200) + Loops.fields(n * 4);
            if (n % 10 == 0) System.gc();
            stage = n;
        }
        worker.join();
        System.out.println(answer);
        System.out.println(sum);
    }
}
