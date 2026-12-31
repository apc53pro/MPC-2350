import org.lwjgl.input.Mouse;
import org.lwjgl.opengl.Display;
import org.lwjgl.opengl.GL11;
/** Plain pictures for the arrow to be on. */
public class Arrow {
    static void show(int red, int green, int blue) { GL11.glClearColor(red, green, blue, 0); GL11.glClear(GL11.GL_COLOR_BUFFER_BIT); Display.update(); }
    static void square(int x) { GL11.glRecti(x, 40, x + 10, 50); }
    public static void main(String[] args) throws Exception {
        Display.create();
        GL11.glOrtho(0, 640, 0, 480, -1, 1);
        show(0, 0, 1);
        Thread.sleep(3000);
        show(0, 1, 0);
        Mouse.setGrabbed(true);
        show(1, 0, 0);
        Thread.sleep(500);
        Mouse.setGrabbed(false);
        for (int i = 0; i < 3; i++) Display.update();       // nothing new
        Mouse.setCursorPosition(400, 379);
        for (int i = 0; i < 4; i++) { square(20 * i); Display.update(); }           // the rest stays from the pictures before
        System.out.println(Mouse.getX() + " " + Mouse.getY());
    }
}
