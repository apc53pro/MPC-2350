import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import org.lwjgl.util.glu.GLU;
import static org.lwjgl.opengl.ARBMultitexture.*;
import static org.lwjgl.opengl.GL11.*;
/** Fog of three kinds on boxes at five distances, then on a floor that runs under the viewer. */
public class Fog {
    static final float[] FAR = {1, 5, 10, 20, 60};
    static void box(int x, int y, float z) {
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex3f(x, y, z); glTexCoord2f(0, 1); glVertex3f(x, y + 20, z); glTexCoord2f(1, 1); glVertex3f(x + 20, y + 20, z); glTexCoord2f(1, 0); glVertex3f(x + 20, y, z);
        glEnd();
    }
    static FloatBuffer color(float r, float g, float b) { FloatBuffer f = BufferUtils.createFloatBuffer(4); f.put(r).put(g).put(b).put(1).flip(); return f; }
    static int texture(int color) {
        IntBuffer p = BufferUtils.createIntBuffer(1);
        p.put(0, color);
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
        return t;
    }
    static void row(int y) { for (int i = 0; i < 5; i++) box(i * 40, y, 3 - FAR[i]); }       // the model matrix moves it 3 back
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, 0, 100); glMatrixMode(GL_MODELVIEW); glTranslatef(0, 0, -3);
        glClear(GL_COLOR_BUFFER_BIT);
        texture(0xff3264c8);
        glEnable(GL_FOG);
        glFog(GL_FOG_COLOR, color(0.75f, 0.5f, 1));
        int[] modes = {GL_LINEAR, GL_EXP, GL_EXP2};
        glFogf(GL_FOG_START, 5); glFogf(GL_FOG_END, 25);
        for (int m = 0; m < 3; m++) {
            glFogi(GL_FOG_MODE, modes[m]); glFogf(GL_FOG_DENSITY, m == 1 ? 0.1f : 0.05f);
            glColor3f(1, 0.5f, 0); row(m * 40);
            glEnable(GL_TEXTURE_2D); glColor3f(1, 1, 0.5f); glTranslatef(200, 0, 0); row(m * 40); glTranslatef(-200, 0, 0); glDisable(GL_TEXTURE_2D);
        }
        glActiveTextureARB(GL_TEXTURE1_ARB); texture(0xff80ff40); glEnable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);         // with a light of 64, 255, 128
        glEnable(GL_TEXTURE_2D); glFogi(GL_FOG_MODE, GL_LINEAR); glColor3f(1, 1, 1);
        row(120);
        glActiveTextureARB(GL_TEXTURE1_ARB); glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glColor4f(1, 1, 1, 0.5f);
        glTranslatef(200, 0, 0); row(120); glTranslatef(-200, 0, 0);                    // on black: half of it
        glDisable(GL_TEXTURE_2D); glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
        glDisable(GL_FOG); glColor3f(1, 1, 1); glTranslatef(400, 0, 0); glDisable(GL_BLEND); row(120); glEnable(GL_BLEND); glEnable(GL_FOG); glColor3f(1, 0.5f, 0); row(120); glTranslatef(-400, 0, 0);
        glDisable(GL_BLEND);
        glPushAttrib(GL_FOG_BIT); glFog(GL_FOG_COLOR, color(0, 0, 0)); glFogf(GL_FOG_END, 6); glDisable(GL_FOG); glColor3f(1, 1, 1);
        box(400, 0, 3 - 15);                                                            // no fog
        glPopAttrib();
        box(440, 0, 3 - 15);                                                            // and again, half of it
        System.out.println(glIsEnabled(GL_FOG) + " " + glGetFloat(GL_FOG_END) + " " + glGetInteger(GL_FOG_MODE) + " " + glGetError());
        glFogi(GL_FOG_MODE, 77); System.out.println(Integer.toHexString(glGetError()));
        glFogf(GL_FOG_DENSITY, -1); System.out.println(Integer.toHexString(glGetError()));
        Display.update();

        glClear(GL_COLOR_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION); glLoadIdentity(); GLU.gluPerspective(90, 4 / 3f, 0.05f, 100); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        glFogf(GL_FOG_START, 0); glFogf(GL_FOG_END, 40);
        glEnable(GL_SCISSOR_TEST); glScissor(100, 0, 440, 480);
        for (int side = 0; side < 2; side++) {                                          // left plain, right with a texture
            if (side == 1) glEnable(GL_TEXTURE_2D);
            glColor3f(side == 1 ? 1 : 0, side == 1 ? 1 : 0.5f, side == 1 ? 1 : 0);
            glBegin(GL_QUADS);
            for (int z = 4; z > -60; z -= 2) {
                float left = side == 1 ? 0 : -80, right = left + 80;
                glVertex3f(left, -1.5f, z); glVertex3f(right, -1.5f, z); glVertex3f(right, -1.5f, z - 2); glVertex3f(left, -1.5f, z - 2);
            }
            glEnd();
        }
        Display.update();
        for (int mode : new int[] {GL_LINEAR, GL_EXP}) {                                // one square from behind the viewer to the far end
            glClear(GL_COLOR_BUFFER_BIT);
            glFogi(GL_FOG_MODE, mode); glFogf(GL_FOG_DENSITY, 0.05f);
            for (int side = 0; side < 2; side++) {
                if (side == 1) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
                glColor3f(side == 1 ? 1 : 0, side == 1 ? 1 : 0.5f, side == 1 ? 1 : 0);
                float left = side == 1 ? 0 : -80, right = left + 80;
                glBegin(GL_QUADS); glVertex3f(left, -1.5f, 60); glVertex3f(right, -1.5f, 60); glVertex3f(right, -1.5f, -60); glVertex3f(left, -1.5f, -60); glEnd();
            }
            Display.update();
        }
    }
}
