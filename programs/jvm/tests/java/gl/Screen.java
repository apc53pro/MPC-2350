import java.nio.*;
import java.util.Arrays;
import org.lwjgl.BufferUtils;
import org.lwjgl.input.*;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Milestone 6's test on the board: draws, reads the screen back and compares. Then it measures, and last it shows what mouse and keys do. */
public class Screen {
    interface Part { boolean run() throws Exception; }
    static final StringBuilder wrong = new StringBuilder();
    static final int SIDE = 256, MANY = 60;

    static void part(String name, Part p) {
        long start = System.nanoTime();
        boolean right;
        try { right = p.run() & glGetError() == 0; } catch (Exception | Error e) { e.printStackTrace(); right = false; }
        System.out.println("part " + name + (right ? " ok " : " WRONG ") + (System.nanoTime() - start) / 1000000 + " ms");
        if (!right) wrong.append(' ').append(name);
    }
    static final ByteBuffer pixel = BufferUtils.createByteBuffer(4);
    /** Whether the screen has this color there, about; y from the top. */
    static boolean see(int x, int y, int rgb) {
        glReadPixels(x, 479 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        int red = pixel.get(0) & 255, green = pixel.get(1) & 255, blue = pixel.get(2) & 255;
        if (Math.abs(red - (rgb >> 16)) <= 9 && Math.abs(green - (rgb >> 8 & 255)) <= 9 && Math.abs(blue - (rgb & 255)) <= 9) return true;
        System.out.println("  at " + x + ", " + y + ": " + Integer.toHexString(red << 16 | green << 8 | blue) + ", wanted " + Integer.toHexString(rgb));
        return false;
    }
    static void color(int rgb) { glColor3f((rgb >> 16) / 255f, (rgb >> 8 & 255) / 255f, (rgb & 255) / 255f); }
    static void box(int x, int y, int w, int h, float z) {
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex3f(x, y, z); glTexCoord2f(0, 1); glVertex3f(x, y + h, z); glTexCoord2f(1, 1); glVertex3f(x + w, y + h, z); glTexCoord2f(1, 0); glVertex3f(x + w, y, z);
        glEnd();
    }
    static void clear(int rgb) {
        glClearColor((rgb >> 16) / 255f, (rgb >> 8 & 255) / 255f, (rgb & 255) / 255f, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    static final int[] row = new int[SIDE * SIDE];
    static final IntBuffer picture = BufferUtils.createIntBuffer(SIDE * SIDE);
    static void fill(int rgb, int from, int to) { Arrays.fill(row, from, to, 0xff000000 | (rgb & 255) << 16 | rgb & 0xff00 | rgb >> 16); }
    static int texture(int side) {
        picture.clear();
        picture.put(row, 0, side * side).flip();
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        return t;
    }
    static int shade(int i) { return i * 4 << 16 | (i % 8) * 32 << 8 | 255 - i * 4; }
    static void polygons() { for (int i = 0; i < 2000; i++) { color(shade(i % 60)); box(i % 50 * 12, i / 50 * 12, 8, 8, 0); } }

    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1);
        part("corners", () -> {
            clear(0x000080);
            color(0xff0000); box(0, 0, 8, 8, 0); color(0x00ff00); box(632, 0, 8, 8, 0); color(0x0000ff); box(0, 472, 8, 8, 0); color(0xffffff); box(632, 472, 8, 8, 0);
            boolean right = see(0, 0, 0xff0000) & see(7, 7, 0xff0000) & see(8, 8, 0x000080) & see(639, 0, 0x00ff00) & see(0, 479, 0x0000ff) & see(639, 479, 0xffffff) & see(631, 471, 0x000080) & see(320, 240, 0x000080);
            Display.update();
            return right;
        });
        part("texture", () -> {
            fill(0xff8000, 0, 8 * 8); fill(0x0080ff, 0, 1); fill(0x80ff00, 63, 64);
            int t = texture(8);
            clear(0);
            glEnable(GL_TEXTURE_2D);
            glColor3f(1, 1, 1); box(100, 100, 64, 64, 0);
            glColor3f(0.5f, 0.5f, 0.5f); box(300, 100, 64, 64, 0);
            glDisable(GL_TEXTURE_2D);
            boolean right = see(101, 101, 0x0080ff) & see(107, 107, 0x0080ff) & see(108, 101, 0xff8000) & see(163, 163, 0x80ff00) & see(330, 130, 0x804000) & see(164, 164, 0);
            Display.update();
            glDeleteTextures(t);
            return right;
        });
        part("depth", () -> {
            clear(0);
            glEnable(GL_DEPTH_TEST);
            color(0xff0000); box(100, 100, 100, 100, 0.5f); color(0x00ff00); box(150, 150, 100, 100, 0); color(0x0000ff); box(120, 120, 100, 100, 0.25f);
            glDisable(GL_DEPTH_TEST);
            boolean right = see(110, 110, 0xff0000) & see(160, 160, 0xff0000) & see(210, 210, 0x0000ff) & see(240, 240, 0x00ff00);
            Display.update();
            return right;
        });
        part("blending", () -> {
            clear(0);
            color(0xff0000); box(100, 100, 100, 100, 0);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glColor4f(0, 1, 0, 0.5f); box(150, 100, 100, 100, 0);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE); glColor4f(0, 0, 1, 1); box(100, 150, 50, 50, 0);
            glDisable(GL_BLEND);
            boolean right = see(110, 110, 0xff0000) & see(170, 110, 0x808000) & see(220, 110, 0x008000) & see(110, 170, 0xff00ff);
            Display.update();
            return right;
        });
        part("screen-copy", () -> {
            clear(0);
            color(0xffff00); box(0, 224, 256, 256, 0); color(0x00ffff); box(0, 224, 128, 64, 0);
            fill(0, 0, SIDE * SIDE);
            int t = texture(SIDE);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, SIDE, SIDE);
            glEnable(GL_TEXTURE_2D); glColor3f(1, 1, 1); box(300, 0, 128, 128, 0); glDisable(GL_TEXTURE_2D);
            boolean right = see(310, 10, 0xffff00) & see(310, 120, 0x00ffff) & see(420, 120, 0xffff00);       // upside down
            Display.update();
            glDeleteTextures(t);
            return right;
        });
        part("polygons", () -> {
            clear(0);
            polygons();
            see(0, 0, shade(0));                                        // what is there so far is drawn
            glPushMatrix(); glTranslatef(0, 0, 0); polygons(); glPopMatrix();
            boolean right = true;
            for (int i = 0; i < 2000; i += 37) right &= see(i % 50 * 12 + 4, i / 50 * 12 + 4, shade(i % 60)) & see(i % 50 * 12 + 10, i / 50 * 12 + 4, 0);
            Display.update();
            return right;
        });
        part("textures", () -> {                                        // twice as much as graphics memory holds
            int[] all = new int[MANY];
            for (int i = 0; i < MANY; i++) { fill(shade(i), 0, SIDE * SIDE); all[i] = texture(SIDE); }
            clear(0);
            glEnable(GL_TEXTURE_2D); glColor3f(1, 1, 1);
            for (int i = 0; i < MANY; i++) { glBindTexture(GL_TEXTURE_2D, all[i]); box(i % 10 * 40, i / 10 * 40, 32, 32, 0); }
            glDisable(GL_TEXTURE_2D);
            boolean right = true;
            for (int i = 0; i < MANY; i += 7) right &= see(i % 10 * 40 + 16, i / 10 * 40 + 16, shade(i));
            Display.update();
            for (int t : all) glDeleteTextures(t);
            return right;
        });
        ByteBuffer screen = BufferUtils.createByteBuffer(640 * 480 * 3);
        part("time-read-600-KB", () -> { glReadPixels(0, 0, 640, 480, GL_RGB, GL_UNSIGNED_BYTE, screen); return true; });
        fill(0x336699, 0, SIDE * SIDE);
        int sent = texture(SIDE);
        part("time-send-1-MB", () -> {
            glEnable(GL_TEXTURE_2D);
            for (int i = 0; i < 8; i++) { picture.rewind(); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SIDE, SIDE, GL_RGBA, GL_UNSIGNED_BYTE, picture); box(0, 0, 1, 1, 0); }
            glDisable(GL_TEXTURE_2D);
            return see(0, 0, 0x336699);
        });
        part("time-2000-polygons", () -> { polygons(); return see(4, 4, shade(0)); });
        part("time-60-pictures", () -> { for (int i = 0; i < 60; i++) { clear(i << 18); Display.update(); } return true; });
        System.out.println(wrong.length() == 0 ? "all right" : "wrong:" + wrong);
        glDeleteTextures(sent);
        field();
        Display.destroy();
    }
    /** A square is where the mouse is; it is red, green or blue while a button is down. Each key that is down makes a bar at its number. */
    static void field() {
        System.out.println("field: move the mouse, click, turn the wheel, press keys; Escape ends it, or a minute");
        long end = System.nanoTime() + 60_000_000_000L;
        while (System.nanoTime() < end && !Keyboard.isKeyDown(Keyboard.KEY_ESCAPE)) {
            while (Keyboard.next()) System.out.println("key " + Keyboard.getKeyName(Keyboard.getEventKey()) + (Keyboard.getEventKeyState() ? " down " + (int) Keyboard.getEventCharacter() : " up"));
            while (Mouse.next()) {
                if (Mouse.getEventButton() >= 0) System.out.println("button " + Mouse.getEventButton() + (Mouse.getEventButtonState() ? " down at " : " up at ") + Mouse.getEventX() + " " + Mouse.getEventY());
                if (Mouse.getEventDWheel() != 0) System.out.println("wheel " + Mouse.getEventDWheel());
            }
            clear(0x203040);
            color(Mouse.isButtonDown(0) ? 0xff0000 : Mouse.isButtonDown(1) ? 0x00ff00 : Mouse.isButtonDown(2) ? 0x0000ff : 0xffffff);
            box(Mouse.getX() - 20, 479 - Mouse.getY() - 20, 40, 40, 0);
            color(0xffff00);
            for (int i = 0; i < 256; i++) if (Keyboard.isKeyDown(i)) box(i * 5 / 2, 440, 2, 40, 0);
            Display.update();
        }
        System.out.println("mouse at " + Mouse.getX() + " " + Mouse.getY());
    }
}
