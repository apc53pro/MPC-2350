import java.nio.ByteBuffer;
import org.lwjgl.BufferUtils;
import org.lwjgl.input.*;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** The same picture again and again, with all that lies in graphics memory: textures, a copy of the screen, and what a list draws. Prints keys and buttons. */
public class Lost {
    static int texture(int side, int color) {
        ByteBuffer b = BufferUtils.createByteBuffer(side * side * 4);
        for (int i = 0; i < side * side; i++) b.putInt((i + i / side) % 2 == 0 ? color : 0xffffffff);
        b.flip();
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, b);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        return t;
    }
    static void box(int t, int x, int y, int side) {
        glBindTexture(GL_TEXTURE_2D, t);
        glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2i(x, y); glTexCoord2f(0, 1); glVertex2i(x, y + side); glTexCoord2f(1, 1); glVertex2i(x + side, y + side); glTexCoord2f(1, 0); glVertex2i(x + side, y); glEnd();
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1);
        glEnable(GL_TEXTURE_2D);
        int red = texture(32, 0xff0000ff), green = texture(16, 0x00ff00ff), copy = texture(32, 0x000000ff), list = glGenLists(1);
        glNewList(list, GL_COMPILE); box(green, 100, 0, 64); box(red, 200, 0, 64); glEndList();
        glClearColor(0, 0, 0.5f, 0);
        for (int n = Integer.parseInt(args[0]); n > 0; n--) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            box(red, 0, 448, 32);                           // the lower left corner
            glBindTexture(GL_TEXTURE_2D, copy);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 32, 32);
            glCallList(list);
            box(copy, 300, 100, 128);
            Display.update();
            while (Keyboard.next()) System.out.println(Keyboard.getKeyName(Keyboard.getEventKey()) + " " + Keyboard.getEventKeyState());
            while (Mouse.next()) if (Mouse.getEventButton() >= 0) System.out.println("button " + Mouse.getEventButton() + " " + Mouse.getEventButtonState());
        }
        System.out.println(Keyboard.isKeyDown(Keyboard.KEY_W) + " " + Mouse.isButtonDown(0) + " " + glGetError());
    }
}
