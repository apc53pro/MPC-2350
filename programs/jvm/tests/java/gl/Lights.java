import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.ARBMultitexture.*;
import static org.lwjgl.opengl.GL11.*;
/** A second texture that is looked up at the corners, as games light their worlds. gl_tests.py knows what each box must look like. */
public class Lights {
    static final int[] SX = {0, 0, 20, 20}, SY = {0, 20, 20, 0};
    static int texture(int width, int height, int filter, IntBuffer pixels) {
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        return t;
    }
    static void wraps(int how) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, how); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, how); }
    /** x y z, s t, light s t as shorts: 24 bytes a corner. */
    static ByteBuffer corners(int x, int y, int s, int t) {
        ByteBuffer b = BufferUtils.createByteBuffer(96);
        for (int i = 0; i < 4; i++) b.putFloat(x + SX[i]).putFloat(y + SY[i]).putFloat(0).putFloat(SX[i] / 20f).putFloat(SY[i] / 20f).putShort((short) s).putShort((short) t);
        b.flip();
        return b;
    }
    static ByteBuffer at(ByteBuffer b, int place) { b.position(place); ByteBuffer c = b.slice().order(ByteOrder.nativeOrder()); b.position(0); return c; }
    static void arrays(int x, int y, int s, int t, boolean light) {
        ByteBuffer b = corners(x, y, s, t);
        glVertexPointer(3, GL_FLOAT, 24, b); glEnableClientState(GL_VERTEX_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, 24, at(b, 12)); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        if (light) {
            glClientActiveTextureARB(GL_TEXTURE1_ARB);
            glTexCoordPointer(2, 24, at(b, 20).asShortBuffer()); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            glClientActiveTextureARB(GL_TEXTURE0_ARB);
        }
        glDrawArrays(GL_QUADS, 0, 4);
        if (light) { glClientActiveTextureARB(GL_TEXTURE1_ARB); glDisableClientState(GL_TEXTURE_COORD_ARRAY); glClientActiveTextureARB(GL_TEXTURE0_ARB); }
        glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    static void box(int x, int y, float s0, float t0, float s1, float t1) {          // the light changes from left to right
        glBegin(GL_QUADS);
        for (int i = 0; i < 4; i++) { glTexCoord2f(SX[i] / 20f, SY[i] / 20f); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, SX[i] == 0 ? s0 : s1, SX[i] == 0 ? t0 : t1); glVertex2i(x + SX[i], y + SY[i]); }
        glEnd();
    }
    static void light(boolean on) { glActiveTextureARB(GL_TEXTURE1_ARB); if (on) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB); }
    public static void main(String[] args) throws Exception {
        Display.create();
        System.out.println(GLContext.getCapabilities().GL_ARB_multitexture + " " + GLContext.getCapabilities().OpenGL13 + " " + glGetString(GL_EXTENSIONS) + " " + glGetInteger(0x84e2));
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1); glMatrixMode(GL_MODELVIEW);
        glClear(GL_COLOR_BUFFER_BIT);
        IntBuffer lights = BufferUtils.createIntBuffer(256), white = BufferUtils.createIntBuffer(8), wide = BufferUtils.createIntBuffer(256), plain = BufferUtils.createIntBuffer(4);
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) lights.put(y * 16 + x, 0xff000000 | (255 - 8 * x) << 16 | y * 17 << 8 | x * 17);
        for (int i = 0; i < 256; i++) wide.put(i, 0xff000000 | (i % 32) * 8 << 16 | (i / 32) * 32 << 8 | (i % 2) * 255);
        for (int i = 0; i < 8; i++) white.put(i, -1);
        for (int i = 0; i < 4; i++) plain.put(i, 0xff3264c8);
        int picture = texture(2, 2, GL_NEAREST, plain);
        glActiveTextureARB(GL_TEXTURE1_ARB);
        int light = texture(16, 16, GL_LINEAR, lights);
        wraps(0x812f);                                                  // GL_CLAMP_TO_EDGE
        glMatrixMode(GL_TEXTURE); glLoadIdentity(); glScalef(1 / 256f, 1 / 256f, 1 / 256f); glTranslatef(8, 8, 8); glMatrixMode(GL_MODELVIEW);
        System.out.println(glGetInteger(GL_TEXTURE_BINDING_2D) == light);
        glActiveTextureARB(GL_TEXTURE0_ARB);
        System.out.println(glGetInteger(GL_TEXTURE_BINDING_2D) == picture);
        light(true);
        arrays(0, 0, 40, 200, true);                                    // white
        glEnable(GL_TEXTURE_2D);
        arrays(40, 0, 240, 0, true);                                    // both textures
        glDisable(GL_TEXTURE_2D);
        box(80, 0, 100.5f, 33.25f, 100.5f, 33.25f);
        int list = glGenLists(3);
        glNewList(list, GL_COMPILE); arrays(120, 0, 77, 190, true); glEndList();
        glNewList(list + 1, GL_COMPILE); box(160, 0, 77.75f, 190.5f, 77.75f, 190.5f); glEndList();
        glNewList(list + 2, GL_COMPILE); arrays(200, 0, 0, 0, false); glEndList();
        glCallList(list); glCallList(list + 1);
        glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 200, 100);
        glCallList(list + 2);   // the last one takes the light of the moment
        arrays(240, 0, 0, 0, false);
        box(280, 0, 0, 240, 240, 0);                                    // from corner to corner
        glColor3f(0.5f, 1, 0.25f); arrays(320, 0, 160, 160, true); glColor3f(1, 1, 1);
        arrays(360, 0, -500, 900, true);                                // beyond the edge
        arrays(0, 40, 64, 64, true);                                    // before and after a part of the light changes
        glActiveTextureARB(GL_TEXTURE1_ARB);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 3, 4, 4, 2, GL_RGBA, GL_UNSIGNED_BYTE, white);
        glActiveTextureARB(GL_TEXTURE0_ARB);
        arrays(40, 40, 64, 64, true);
        glActiveTextureARB(GL_TEXTURE1_ARB);
        texture(32, 8, GL_NEAREST, wide);                               // another size, repeating
        glMatrixMode(GL_TEXTURE); glPushMatrix(); glLoadIdentity(); glMatrixMode(GL_MODELVIEW);
        glActiveTextureARB(GL_TEXTURE0_ARB);
        box(80, 40, 0.33f, 0.4f, 0.33f, 0.4f);
        box(120, 40, 5.33f, -3.6f, 5.33f, -3.6f);
        glPushAttrib(GL_ALL_ATTRIB_BITS);
        glActiveTextureARB(GL_TEXTURE1_ARB);
        glMatrixMode(GL_TEXTURE); glPopMatrix(); glMatrixMode(GL_MODELVIEW);
        glBindTexture(GL_TEXTURE_2D, light); glDisable(GL_TEXTURE_2D);
        arrays(160, 40, 0, 0, true);                                    // no light: plain
        glPopAttrib();
        System.out.println((glGetInteger(GL_TEXTURE_BINDING_2D) == picture) + " " + glIsEnabled(GL_TEXTURE_2D));
        glActiveTextureARB(GL_TEXTURE1_ARB); System.out.println((glGetInteger(GL_TEXTURE_BINDING_2D) == light) + " " + glIsEnabled(GL_TEXTURE_2D)); glActiveTextureARB(GL_TEXTURE0_ARB);
        glPushMatrix(); glPopMatrix();
        System.out.println(Integer.toHexString(glGetError()));
        glActiveTextureARB(GL_TEXTURE1_ARB + 1); System.out.println(Integer.toHexString(glGetError()));
        glClientActiveTextureARB(GL_TEXTURE1_ARB + 1); System.out.println(Integer.toHexString(glGetError()));
        Display.update();
    }
}
