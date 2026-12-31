import java.nio.ByteBuffer;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** From the screen into a texture and back, as the game blurs its title, and into the program's own memory. */
public class Mirror {
    static void box(int x, int y, int w, int h) { glBegin(GL_QUADS); glTexCoord2f(0, 1); glVertex2i(x, y); glTexCoord2f(0, 0); glVertex2i(x, y + h); glTexCoord2f(1, 0); glVertex2i(x + w, y + h); glTexCoord2f(1, 1); glVertex2i(x + w, y); glEnd(); }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glColor3f(1, 0, 0); box(0, 224, 256, 256);          // the lower left of the screen
        glColor3f(0, 1, 0); box(0, 224, 128, 64);           // its upper left corner is green
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 256, 256);
        glEnable(GL_TEXTURE_2D); glColor3f(1, 1, 1);
        box(300, 0, 128, 128);
        glColor3f(0.5f, 0.5f, 0.5f); box(450, 0, 64, 64);
        ByteBuffer rows = BufferUtils.createByteBuffer(4 * 3 * 4);
        glReadPixels(126, 254, 4, 3, GL_RGBA, GL_UNSIGNED_BYTE, rows);     // the corner of the green part and one row below
        for (int y = 0; y < 3; y++) { StringBuilder s = new StringBuilder(); for (int x = 0; x < 4; x++) s.append(Integer.toHexString(rows.getInt())).append(' '); System.out.println(s); }
        Display.update();
        System.out.println(glGetError());
    }
}
