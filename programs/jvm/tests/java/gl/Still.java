import org.lwjgl.input.Keyboard;
import org.lwjgl.opengl.*;
/** Draws only when there is a reason: a key, or with "dirty" when the window says that it must be drawn again. */
public class Still {
    static void draw(int n) { GL11.glClearColor(n % 2, n / 2 % 2, n / 4 % 2, 0); GL11.glClear(GL11.GL_COLOR_BUFFER_BIT); Display.update(); }
    public static void main(String[] args) throws Exception {
        Display.create();
        int n = 1;
        draw(n);
        for (int dirty = 0; ; Thread.sleep(10)) {
            Display.processMessages();
            boolean again = false;
            if (Display.isDirty()) { System.out.println("dirty " + ++dirty); again = args[0].equals("dirty"); }
            while (Keyboard.next()) if (Keyboard.getEventKeyState()) { if (Keyboard.getEventKey() == Keyboard.KEY_ESCAPE) return; n++; again = true; }
            if (again) draw(n);
        }
    }
}
