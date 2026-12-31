import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Corner colors, two pictures. */
public class Triangle {
    public static void main(String[] args) throws Exception {
        Display.setDisplayMode(new DisplayMode(640, 480));
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 0, 480, -1, 1); glMatrixMode(GL_MODELVIEW);       // y upward, as OpenGL has it
        for (int i = 0; i < 2; i++) {
            glClearColor(0, 0, i, 1); glClear(GL_COLOR_BUFFER_BIT);
            glBegin(GL_TRIANGLES);
            glColor3f(1, 0, 0); glVertex2f(100, 100);
            glColor3f(0, 1, 0); glVertex2f(500, 100);
            glColor3f(1, 1, 1); glVertex2f(100, 400);
            glEnd();
            Display.update();
        }
        System.out.println(glGetError() + " " + glGetString(GL_VERSION) + " " + Display.getDisplayMode() + " " + Display.isCloseRequested());
        Display.destroy();
    }
}
