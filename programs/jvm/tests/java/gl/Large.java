import org.lwjgl.input.Mouse;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** A window larger than the screen is shown smaller. */
public class Large {
    public static void main(String[] args) throws Exception {
        Display.setDisplayMode(new DisplayMode(1280, 960));
        Display.create();
        glViewport(0, 0, 1280, 960);
        glMatrixMode(GL_PROJECTION); glOrtho(0, 1280, 960, 0, -1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glColor3f(1, 0, 0); glRectf(1200, 0, 1280, 80);
        glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 100, 100);
        glColor3f(0, 1, 0); glRectf(0, 0, 1280, 960);
        Display.update();
        while (Mouse.next()) System.out.println(Mouse.getEventX() + " " + Mouse.getEventY() + " " + Mouse.getEventDX());
        Mouse.setCursorPosition(1000, 900);
        System.out.println(Display.getWidth() + " " + Display.getHeight() + " " + glGetInteger(GL_MAX_TEXTURE_SIZE) + " " + Mouse.getX() + " " + Mouse.getY());
    }
}
