import java.nio.ByteBuffer;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Nothing but heavy calls: sends textures, or reads the screen. */
public class Busy {
    public static void main(String[] args) throws Exception {
        Display.create();
        ByteBuffer b = BufferUtils.createByteBuffer(640 * 480 * 4);
        glBindTexture(GL_TEXTURE_2D, glGenTextures());
        glClear(GL_COLOR_BUFFER_BIT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, b);
        glEnable(GL_TEXTURE_2D);
        glBegin(GL_TRIANGLES); glVertex2f(0, 0); glVertex2f(0, 1); glVertex2f(1, 0); glEnd();
        Display.update();
        System.out.println("busy");
        for (;;) {
            if (args[0].equals("read")) { glReadPixels(0, 0, 640, 480, GL_RGBA, GL_UNSIGNED_BYTE, b); continue; }
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, b);
        }
    }
}
