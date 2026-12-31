import org.lwjgl.opengl.*;
/** Pictures without any work, and the program's two clocks. */
public class Pace {
    public static void main(String[] args) throws Exception {
        Display.create();
        Display.update();
        long nanos = System.nanoTime(), millis = System.currentTimeMillis(), last = nanos;
        boolean back = false;
        for (int i = 0; i < 20; i++) { Display.update(); long now = System.nanoTime(); back |= now < last; last = now; }
        System.out.println((System.nanoTime() - nanos) / 1000000 + " " + (System.currentTimeMillis() - millis) + " " + back);
    }
}
