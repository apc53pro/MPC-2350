import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Text as the game draws it: a texture with 16 x 16 letters of 8 x 8, a display list for each, and a list with colors. */
public class Letters {
    static final long H = 0x4242427E42424200L, I = 0x7C10101010107C00L;
    public static void main(String[] args) throws Exception {
        Display.create();
        ByteBuffer picture = BufferUtils.createByteBuffer(128 * 128 * 4);
        for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
            int c = x / 8 + y / 8 * 16;
            long rows = c == 'H' ? H : c == 'I' ? I : 0;
            boolean on = rows << (y % 8 * 8 + x % 8) < 0;
            picture.putInt(on ? 0xffffffff : 0x00ffffff);
        }
        picture.flip();
        IntBuffer name = BufferUtils.createIntBuffer(1);
        glGenTextures(name);
        glBindTexture(GL_TEXTURE_2D, name.get(0));
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        int base = glGenLists(256 + 2);
        for (int c = 0; c < 256; c++) {
            glNewList(base + c, GL_COMPILE);
            float s = c % 16 / 16f, t = c / 16 / 16f, side = 7.99f / 128;
            glBegin(GL_QUADS);
            glTexCoord2f(s, t); glVertex2f(0, 0); glTexCoord2f(s, t + side); glVertex2f(0, 7.99f);
            glTexCoord2f(s + side, t + side); glVertex2f(7.99f, 7.99f); glTexCoord2f(s + side, t); glVertex2f(7.99f, 0);
            glEnd();
            glTranslatef(8, 0, 0);
            glEndList();
        }
        glNewList(base + 256, GL_COMPILE); glColor3f(1, 1, 0); glEndList();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 320, 240, 0, 1000, 3000); glMatrixMode(GL_MODELVIEW); glTranslatef(0, 0, -2000);
        glClearColor(0, 0, 1, 0); glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_TEXTURE_2D); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.1f);
        glPushMatrix();
        glTranslatef(10, 20, 0);
        IntBuffer text = BufferUtils.createIntBuffer(16);
        for (int c : new int[] {'H', 'I', ' ', 256, 'H'}) text.put(base + c);
        text.flip();
        glCallLists(text);
        glPopMatrix();
        glDeleteLists(base, 258);
        text.rewind();
        glCallLists(text);
        Display.update();
        System.out.println(glGetError() + " " + glIsList(base));
    }
}
