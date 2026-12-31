import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.input.Keyboard;
import org.lwjgl.opengl.Display;
import org.lwjgl.util.glu.GLU;
import static org.lwjgl.opengl.GL11.*;

/** A small 3D scene to play with by keyboard. Java 8 and LWJGL 2, OpenGL 1.1 only. The keys are shown on the screen. */
public class Show3D {
    // The letters, 5 x 7: a byte for each row, the leftmost dot is 16.
    static final String FONT = "A0E11111F111111 B1E11111E11111E C0E11101010110E D1E11111111111E E1F10101E10101F F1F10101E101010 G0E11101713110F H1111111F111111 "
        + "I0E04040404040E J0702020202120C K11121418141211 L1010101010101F M111B1515111111 N11191513111111 O0E11111111110E P1E11111E101010 Q0E11111115120D "
        + "R1E11111E141211 S0F10100E01011E T1F040404040404 U1111111111110E V11111111110A04 W1111111515150A X11110A040A1111 Y11110A04040404 Z1F01020408101F "
        + "00E11131519110E 1040C040404040E 20E11010204081F 31F02040201110E 402060A121F0202 51F101E0101110E 60608101E11110E 71F010204080808 80E11110E11110E "
        + "90E11110F01020C :00040000000400 .00000000000606 -0000001F000000 /00010204081000 +0004041F040400";
    static final float[][] FACES = {        // four corners, the direction for the light
        {-1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, 1, 0, 0, 1}, {1, -1, -1, -1, -1, -1, -1, 1, -1, 1, 1, -1, 0, 0, -1}, {1, -1, 1, 1, -1, -1, 1, 1, -1, 1, 1, 1, 1, 0, 0},
        {-1, -1, -1, -1, -1, 1, -1, 1, 1, -1, 1, -1, -1, 0, 0}, {-1, 1, 1, 1, 1, 1, 1, 1, -1, -1, 1, -1, 0, 1, 0}, {-1, -1, -1, 1, -1, -1, 1, -1, 1, -1, -1, 1, 0, -1, 0}};
    static final float[][] COLORS = {{1, 1, 1}, {1, 0.45f, 0.4f}, {0.45f, 1, 0.5f}, {0.5f, 0.65f, 1}, {1, 0.9f, 0.4f}};
    static final int CHECKS = 0, CRATE = 1, LETTERS = 2;

    static final int[] texture = new int[3], ring = new int[2];
    static int letters, frames, rate, color;
    static float around = 30, above = 25, away = 11;                                // the viewer
    static float crateX = -2.5f, crateZ = 2, height, speed, door, angle, light = 1;
    static boolean open, lamp = true, spin = true, glass = true, help = true, running = true;
    static final boolean[] tapped = new boolean[256];           // pressed since the last picture, even if it is up again

    public static void main(String[] args) throws Exception {
        Display.setTitle("Show3D");
        Display.create();
        Keyboard.create();
        prepare();
        System.out.println("Show3D: " + glGetString(GL_RENDERER) + ", OpenGL " + glGetString(GL_VERSION));
        long last = System.nanoTime(), second = last;
        int shown = 0;
        while (running && !Display.isCloseRequested()) {
            keys();
            long now = System.nanoTime();
            move(Math.min((now - last) / 1e9f, 0.1f));          // slow pictures make a slow world, not a jumping one
            last = now;
            draw();
            Display.update();
            frames++;
            shown++;
            if (now - second >= 1000000000L) { rate = Math.round(shown * 1e10f / (now - second)); shown = 0; second = now; }
        }
        int error = glGetError();
        Display.destroy();
        System.out.println(frames + " pictures, the last rate " + rate / 10 + "." + rate % 10 + " a second, OpenGL error " + error);
    }

    // ---- keys ----

    static boolean down(int key) { return tapped[key] || Keyboard.isKeyDown(key); }
    static void keys() {
        java.util.Arrays.fill(tapped, false);
        while (Keyboard.next()) {
            int key = Keyboard.getEventKey();
            if (!Keyboard.getEventKeyState() || key < 0 || key > 255) continue;
            tapped[key] = true;
            switch (key) {
                case Keyboard.KEY_1: open = !open; say("door " + (open ? "opens" : "closes")); break;
                case Keyboard.KEY_2: lamp = !lamp; say("lamp " + (lamp ? "on" : "off")); break;
                case Keyboard.KEY_3: spin = !spin; say("ring " + (spin ? "turns" : "stands")); break;
                case Keyboard.KEY_4: glass = !glass; say("glass " + (glass ? "there" : "gone")); break;
                case Keyboard.KEY_C: color = (color + 1) % COLORS.length; say("color " + color); break;
                case Keyboard.KEY_SPACE: if (height == 0) { speed = 5; say("jump"); } break;
                case Keyboard.KEY_H: help = !help; break;
                case Keyboard.KEY_R: around = 30; above = 25; away = 11; crateX = -2.5f; crateZ = 2; say("back to the start"); break;
                case Keyboard.KEY_ESCAPE: running = false; break;
            }
        }
    }
    static void say(String what) { System.out.println("picture " + frames + ": " + what); }

    static float step(float now, float to, float most) { return now < to ? Math.min(to, now + most) : Math.max(to, now - most); }
    static float within(float v, float low, float high) { return v < low ? low : v > high ? high : v; }
    static void move(float time) {
        float turn = 90 * time, way = 3 * time, side = 0, front = 0;
        if (down(Keyboard.KEY_LEFT)) around -= turn;
        if (down(Keyboard.KEY_RIGHT)) around += turn;
        if (down(Keyboard.KEY_UP)) above += turn / 2;
        if (down(Keyboard.KEY_DOWN)) above -= turn / 2;
        if (down(Keyboard.KEY_Q)) away -= 2 * way;
        if (down(Keyboard.KEY_E)) away += 2 * way;
        above = within(above, 5, 80);
        away = within(away, 5, 20);
        if (down(Keyboard.KEY_A)) side -= way;
        if (down(Keyboard.KEY_D)) side += way;
        if (down(Keyboard.KEY_W)) front += way;
        if (down(Keyboard.KEY_S)) front -= way;
        float sin = (float) Math.sin(Math.toRadians(around)), cos = (float) Math.cos(Math.toRadians(around));
        crateX = within(crateX + side * cos + front * sin, -5, 5);      // away from the viewer is always W
        crateZ = within(crateZ + side * sin - front * cos, -1.8f, 5);
        speed -= 12 * time;
        height += speed * time;
        if (height <= 0) height = speed = 0;
        door = step(door, open ? 100 : 0, 120 * time);
        light = step(light, lamp ? 1 : 0.35f, 2 * time);
        if (spin) angle = (angle + 70 * time) % 360;
    }

    // ---- pictures ----

    static void draw() {
        glClearColor(0.45f * light, 0.6f * light, 0.85f * light, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        GLU.gluPerspective(55, 640f / 480, 0.5f, 60);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, -0.7f, -away);
        glRotatef(above, 1, 0, 0);
        glRotatef(around, 0, 1, 0);
        glEnable(GL_DEPTH_TEST);

        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texture[CHECKS]);
        glColor3f(light, light, light);
        glBegin(GL_QUADS);
        for (int x = -6; x < 6; x += 4) for (int z = -6; z < 6; z += 4) {
            glTexCoord2f(0, 0); glVertex3f(x, 0, z); glTexCoord2f(0, 2); glVertex3f(x, 0, z + 4);
            glTexCoord2f(2, 2); glVertex3f(x + 4, 0, z + 4); glTexCoord2f(2, 0); glVertex3f(x + 4, 0, z);
        }
        glEnd();
        shadow(crateX, crateZ, 0.75f - 0.15f * height);
        shadow(2.5f, 1.5f, 1.2f);

        glEnable(GL_CULL_FACE);
        glBindTexture(GL_TEXTURE_2D, texture[CRATE]);
        glPushMatrix();
        glTranslatef(crateX, 0.7f + height, crateZ);
        glScalef(0.7f, 0.7f, 0.7f);
        box(COLORS[color][0], COLORS[color][1], COLORS[color][2]);
        glPopMatrix();
        glDisable(GL_TEXTURE_2D);

        block(-3.5f, 1.5f, -3, 2.5f, 1.5f, 0.2f, 0.75f, 0.55f, 0.45f);          // the wall, with a gap for the door
        block(3.5f, 1.5f, -3, 2.5f, 1.5f, 0.2f, 0.75f, 0.55f, 0.45f);
        block(0, 2.75f, -3, 1, 0.25f, 0.2f, 0.75f, 0.55f, 0.45f);
        glPushMatrix();
        glTranslatef(-1, 0, -3);
        glRotatef(-door, 0, 1, 0);
        block(1, 1.25f, 0, 1, 1.25f, 0.08f, 0.55f, 0.33f, 0.15f);
        block(1.75f, 1.2f, 0.14f, 0.08f, 0.08f, 0.08f, 1, 0.85f, 0.2f);
        glPopMatrix();

        block(-4.5f, 1.5f, -1, 0.08f, 1.5f, 0.08f, 0.4f, 0.4f, 0.45f);          // the lamp
        glPushMatrix();
        glTranslatef(-4.5f, 3.1f, -1);
        glScalef(0.3f, 0.3f, 0.3f);
        float was = light;
        light = 1;
        if (lamp) box(1, 1, 0.6f); else box(0.25f, 0.25f, 0.3f);
        light = was;
        glPopMatrix();

        glPushMatrix();
        glTranslatef(2.5f, 1.6f, 1.5f);
        glRotatef(angle, 0, 1, 0);
        glRotatef(65, 1, 0, 0);
        glCallList(ring[light > 0.7f ? 0 : 1]);
        glPopMatrix();

        if (glass) {                                            // last, since one sees through it
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(false);
            glColor4f(0.3f, 0.8f, 1, 0.4f);
            glDisable(GL_CULL_FACE);
            glBegin(GL_QUADS);
            glVertex3f(-1, 0, 3.5f); glVertex3f(2, 0, 3.5f); glVertex3f(2, 2, 3.5f); glVertex3f(-1, 2, 3.5f);
            glEnd();
            glDepthMask(true);
            glDisable(GL_BLEND);
        }
        glDisable(GL_CULL_FACE);
        words();
    }
    static void shadow(float x, float z, float size) {
        if (size <= 0.1f) return;
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0, 0, 0, 0.45f);
        glBegin(GL_TRIANGLE_FAN);
        glVertex3f(x, 0.03f, z);
        for (int i = 0; i <= 12; i++) glVertex3f(x + size * (float) Math.cos(i * Math.PI / 6), 0.03f, z - size * (float) Math.sin(i * Math.PI / 6));
        glEnd();
        glDisable(GL_BLEND);
        glEnable(GL_TEXTURE_2D);
    }
    static void block(float x, float y, float z, float wide, float high, float deep, float red, float green, float blue) {
        glPushMatrix();
        glTranslatef(x, y, z);
        glScalef(wide, high, deep);
        box(red, green, blue);
        glPopMatrix();
    }
    static void box(float red, float green, float blue) {
        glBegin(GL_QUADS);
        for (float[] f : FACES) {
            float bright = light * (0.7f + 0.3f * f[13] + 0.12f * f[14] - 0.1f * f[12]);
            glColor3f(red * bright, green * bright, blue * bright);
            for (int v = 0; v < 4; v++) {
                glTexCoord2f(v == 1 || v == 2 ? 1 : 0, v < 2 ? 1 : 0);
                glVertex3f(f[3 * v], f[3 * v + 1], f[3 * v + 2]);
            }
        }
        glEnd();
    }
    static void words() {
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, 640, 480, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texture[LETTERS]);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.5f);
        text(10, 10, rate / 10 + "." + rate % 10 + " FPS", false);
        text(500, 10, "H: HELP", help);
        if (help) {
            text(10, 380, "ARROWS: LOOK", down(Keyboard.KEY_LEFT) || down(Keyboard.KEY_RIGHT) || down(Keyboard.KEY_UP) || down(Keyboard.KEY_DOWN));
            text(10, 400, "Q E: ZOOM", down(Keyboard.KEY_Q) || down(Keyboard.KEY_E));
            text(10, 420, "WASD: CRATE", down(Keyboard.KEY_W) || down(Keyboard.KEY_A) || down(Keyboard.KEY_S) || down(Keyboard.KEY_D));
            text(10, 440, "SPACE: JUMP", height > 0);
            text(10, 460, "C: COLOR", down(Keyboard.KEY_C));
            text(250, 380, "1: DOOR", open);
            text(250, 400, "2: LAMP", lamp);
            text(250, 420, "3: RING", spin);
            text(250, 440, "4: GLASS", glass);
            text(440, 440, "R: RESET", down(Keyboard.KEY_R));
            text(440, 460, "ESC: QUIT", false);
        }
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_TEXTURE_2D);
    }
    static void text(int x, int y, String s, boolean on) {      // yellow: held or switched on
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 0) glColor3f(0, 0, 0); else if (on) glColor3f(1, 0.9f, 0.2f); else glColor3f(1, 1, 1);
            glLoadIdentity();
            glTranslatef(x + 2 - 2 * pass, y + 2 - 2 * pass, 0);
            for (int i = 0; i < s.length(); i++) glCallList(letters + s.charAt(i));
        }
    }

    // ---- once at the start ----

    static void image(int which, int side, int[] argb) {
        ByteBuffer b = BufferUtils.createByteBuffer(side * side * 4);
        for (int p : argb) b.put((byte) (p >> 16)).put((byte) (p >> 8)).put((byte) p).put((byte) (p >>> 24));
        b.flip();
        texture[which] = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, texture[which]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, b);
    }
    static void prepare() {
        int[] checks = new int[32 * 32], crate = new int[32 * 32], font = new int[128 * 128];
        for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
            int grain = (x * 7 + y * 13 + x * y) % 11;
            int c = (x / 16 + y / 16) % 2 == 0 ? 0x8a + grain : 0x58 + grain;
            checks[y * 32 + x] = 0xff000000 | c << 16 | c + 16 << 8 | c;
            boolean edge = x < 4 || x > 27 || y < 4 || y > 27, beam = Math.abs(x - y) < 3;
            c = edge ? 0xe0 : beam ? 0xc8 : y % 6 == 0 ? 0x80 : 0xa8;
            c -= grain;
            crate[y * 32 + x] = 0xff000000 | c << 16 | c * 4 / 5 << 8 | c * 3 / 5;
        }
        for (String s : FONT.split(" ")) {
            int c = s.charAt(0);
            for (int y = 0; y < 7; y++) {
                int row = Integer.parseInt(s.substring(1 + 2 * y, 3 + 2 * y), 16);
                for (int x = 0; x < 5; x++) if ((row >> 4 - x & 1) != 0) font[(c / 16 * 8 + y) * 128 + c % 16 * 8 + x] = 0xffffffff;
            }
        }
        image(CHECKS, 32, checks);
        image(CRATE, 32, crate);
        image(LETTERS, 128, font);
        letters = glGenLists(128);
        for (int c = 32; c < 128; c++) {
            float s = c % 16 / 16f, t = c / 16 / 16f, side = 1 / 16f;
            glNewList(letters + c, GL_COMPILE);
            if (c != ' ') {
                glBegin(GL_QUADS);
                glTexCoord2f(s, t); glVertex2f(0, 0); glTexCoord2f(s, t + side); glVertex2f(0, 16);
                glTexCoord2f(s + side, t + side); glVertex2f(16, 16); glTexCoord2f(s + side, t); glVertex2f(16, 0);
                glEnd();
            }
            glTranslatef(12, 0, 0);
            glEndList();
        }
        for (int n = 0; n < 2; n++) {
            ring[n] = glGenLists(1);
            glNewList(ring[n], GL_COMPILE);
            glBegin(GL_QUADS);
            for (int i = 0; i < 20; i++) for (int j = 0; j < 10; j++) { ring(i, j, n); ring(i + 1, j, n); ring(i + 1, j + 1, n); ring(i, j + 1, n); }
            glEnd();
            glEndList();
        }
    }
    static void ring(int i, int j, int dark) {                  // a corner, in the colors of the rainbow
        double a = i * Math.PI / 10, b = j * Math.PI / 5, r = 1 + 0.35 * Math.cos(b);
        double bright = (0.7 + 0.3 * Math.sin(b)) * (dark == 1 ? 0.35 : 1);
        glColor3f((float) (bright * (0.6 + 0.4 * Math.cos(a))), (float) (bright * (0.6 + 0.4 * Math.cos(a - 2.1))), (float) (bright * (0.6 + 0.4 * Math.cos(a + 2.1))));
        glVertex3f((float) (r * Math.cos(a)), (float) (r * Math.sin(a)), (float) (0.35 * Math.sin(b)));
    }
}
