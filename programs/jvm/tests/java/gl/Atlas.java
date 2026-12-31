import java.nio.ByteBuffer;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** One texture with parts that are see-through to a different degree, filled part by part, and partly copied from the screen. White on black shows the alpha. */
public class Atlas {
    static ByteBuffer pixel = BufferUtils.createByteBuffer(4);
    static void box(int x, int y, float s0, float t0, float s1, float t1) {
        glBegin(GL_QUADS); glTexCoord2f(s0, t0); glVertex2i(x, y); glTexCoord2f(s0, t1); glVertex2i(x, y + 40); glTexCoord2f(s1, t1); glVertex2i(x + 40, y + 40); glTexCoord2f(s1, t0); glVertex2i(x + 40, y); glEnd();
        glReadPixels(x + 20, 479 - y - 20, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        System.out.print((pixel.get(0) & 255) / 10 * 10 + " ");
    }
    static ByteBuffer white(int width, int height, int left, int right) {
        ByteBuffer b = BufferUtils.createByteBuffer(width * height * 4);
        for (int i = 0; i < width * height; i++) b.putInt(0xffffff | (i % width < width / 2 ? left : right) << 24);
        b.flip();
        return b;
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1);
        glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, glGenTextures());
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, white(64, 64, 255, 64));
        box(0, 0, 0, 0, 0.5f, 1); box(50, 0, 0.5f, 0, 1, 1); box(100, 0, 7.75f, -1, 8, 0); box(150, 0, 0.75f, 0.9f, 0.7f, 0.2f);     // solid, a quarter, the same after some repeats, and mirrored
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, white(16, 16, 128, 128));
        box(200, 0, 0, 0, 0.25f, 0.25f); box(250, 0, 0.25f, 0, 0.5f, 0.25f);
        System.out.println("parts");
        glBindTexture(GL_TEXTURE_2D, glGenTextures());                  // used while empty, then filled in two parts
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        box(0, 100, 0, 0, 1, 1);
        for (int y = 0; y < 16; y += 8) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, 16, 8, GL_RGBA, GL_UNSIGNED_BYTE, white(16, 8, 64, 64));
        box(50, 100, 0, 0, 1, 1);
        System.out.println("later");
        glBindTexture(GL_TEXTURE_2D, glGenTextures());                  // see-through, and a corner comes from the screen, which is white there
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, white(16, 16, 0, 0));
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 10, 479 - 30, 8, 8);
        box(0, 200, 0, 0, 0.5f, 0.5f); box(50, 200, 0.5f, 0.5f, 1, 1); box(100, 200, 0, 0.5f, 0.5f, 1);
        System.out.println("copied " + glGetError());
    }
}
