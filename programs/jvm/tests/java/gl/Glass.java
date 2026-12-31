import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Blending: a half see-through square over another one, a gradient, light that adds up. */
public class Glass {
    static void box(int x, int y, int w, int h) { glBegin(GL_QUADS); glVertex2i(x, y); glVertex2i(x, y + h); glVertex2i(x + w, y + h); glVertex2i(x + w, y); glEnd(); }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glColor3f(1, 0, 0); box(0, 0, 200, 200);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0, 1, 0, 0.5f); box(100, 100, 200, 200);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glColor4f(0, 0, 1, 1); box(150, 0, 20, 300);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(1, 1, 1, 1); box(400, 0, 200, 400);
        glBegin(GL_QUADS);
        glColor4f(0, 0, 0, 0); glVertex2i(400, 0); glColor4f(0, 0, 0, 1); glVertex2i(400, 400); glVertex2i(600, 400); glColor4f(0, 0, 0, 0); glVertex2i(600, 0);
        glEnd();
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        glColor4f(1, 0, 1, 1); box(410, 0, 10, 50);
        glDisable(GL_BLEND); glColor4f(1, 1, 1, 1); box(0, 350, 60, 40); box(120, 350, 20, 40);
        java.nio.IntBuffer p = org.lwjgl.BufferUtils.createIntBuffer(1); p.put(0, 0xff3264c8);
        glBindTexture(GL_TEXTURE_2D, glGenTextures()); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
        glEnable(GL_TEXTURE_2D); glEnable(GL_BLEND); glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);          // darker where the texture is bright
        glColor3f(0.5f, 0.5f, 0.5f); box(0, 350, 20, 40); glColor3f(0.25f, 0.25f, 0.25f); box(40, 350, 20, 40);
        glDisable(GL_BLEND); glColor3f(1, 1, 1); box(80, 350, 20, 40);                                      // the same texture, plain
        glEnable(GL_BLEND); box(120, 350, 20, 40);
        Display.update();
        System.out.println(glGetError());
    }
}
