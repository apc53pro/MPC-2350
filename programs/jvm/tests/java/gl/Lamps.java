import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** Two lamps far away shine on squares that are turned and have all kinds of normals. */
public class Lamps {
    static final float[][] NORMALS = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}, {0.6f, 0.8f, 0}};
    static FloatBuffer four(double a, double b, double c, double d) { FloatBuffer f = BufferUtils.createFloatBuffer(4); f.put((float) a).put((float) b).put((float) c).put((float) d).flip(); return f; }
    static void place(int x, int y, float size) { glPushMatrix(); glTranslatef(x, y, 0); glRotatef(30, 1, 0, 0); glRotatef(40, 0, 1, 0); glScalef(size, size, size); }
    static void corners(float side) { glVertex2f(-side, -side); glVertex2f(-side, side); glVertex2f(side, side); glVertex2f(side, -side); }
    static void row(int y, float size) {
        for (int i = 0; i < 7; i++) {
            place(20 + i * 40, y, size);
            glNormal3f(NORMALS[i][0], NORMALS[i][1], NORMALS[i][2]);
            glBegin(GL_QUADS); corners(12 / size); glEnd();
            glPopMatrix();
        }
    }
    static void arrays(int normal, boolean bytes) {
        FloatBuffer v = BufferUtils.createFloatBuffer(12), n = BufferUtils.createFloatBuffer(12);
        ByteBuffer b = BufferUtils.createByteBuffer(16);
        float[] at = {-12, -12, -12, 12, 12, 12, 12, -12};
        for (int i = 0; i < 4; i++) {
            v.put(at[2 * i]).put(at[2 * i + 1]).put(0);
            n.put(NORMALS[normal]);
            for (int k = 0; k < 3; k++) b.put((byte) (NORMALS[normal][k] * 127));
            b.put((byte) 0);
        }
        v.flip(); n.flip(); b.flip();
        glVertexPointer(3, 0, v); glEnableClientState(GL_VERTEX_ARRAY);
        if (bytes) glNormalPointer(4, b); else glNormalPointer(0, n);
        glEnableClientState(GL_NORMAL_ARRAY);
        glDrawArrays(GL_QUADS, 0, 4);
        glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_NORMAL_ARRAY);
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -100, 100); glMatrixMode(GL_MODELVIEW);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glEnable(GL_LIGHT1);
        glPushMatrix(); glRotatef(20, 0, 0, 1);                                         // turns the lamps, not the squares
        double length = Math.sqrt(0.04 + 1 + 0.49);
        glLight(GL_LIGHT0, GL_POSITION, four(0.2 / length, 1 / length, -0.7 / length, 0)); glLight(GL_LIGHT1, GL_POSITION, four(-0.2 / length, 1 / length, 0.7 / length, 0));
        glPopMatrix();
        for (int i = 0; i < 2; i++) { glLight(GL_LIGHT0 + i, GL_DIFFUSE, four(0.6, 0.6, 0.3, 1)); glLight(GL_LIGHT0 + i, GL_AMBIENT, four(0, 0, 0, 1)); glLight(GL_LIGHT0 + i, GL_SPECULAR, four(0, 0, 0, 1)); }
        glLightModel(GL_LIGHT_MODEL_AMBIENT, four(0.4, 0.4, 0.4, 1));
        glColor3f(0.8f, 0.5f, 0.3f);
        row(20, 1);                                                                     // the plain material
        glEnable(GL_COLOR_MATERIAL); glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
        row(60, 1);
        row(100, 0.5f);                                                                 // normals twice as long
        glEnable(0x803a); row(140, 0.5f); glDisable(0x803a);            // GL_RESCALE_NORMAL
        glEnable(GL_NORMALIZE); row(180, 0.5f); glDisable(GL_NORMALIZE);
        glLight(GL_LIGHT1, GL_AMBIENT, four(0.1, 0.2, 0.3, 1)); glDisable(GL_LIGHT0); row(220, 1); glEnable(GL_LIGHT0);
        glLight(GL_LIGHT1, GL_AMBIENT, four(0, 0, 0, 1));
        int list = glGenLists(2);
        glNewList(list, GL_COMPILE); arrays(1, true); glEndList();
        glNewList(list + 1, GL_COMPILE); glNormal3f(0, 1, 0); glBegin(GL_QUADS); corners(12); glEnd(); glEndList();
        glNormal3f(0, 0, 1);
        place(20, 260, 1); arrays(2, false); glPopMatrix();
        place(60, 260, 1); arrays(2, true); glPopMatrix();
        place(100, 260, 1); glCallList(list); glPopMatrix();
        place(140, 260, 1); glCallList(list + 1); glPopMatrix();
        place(180, 260, 1);                                                             // the normal of the left side is another one
        glBegin(GL_QUADS); glNormal3f(0, 1, 0); glVertex2f(-12, -12); glVertex2f(-12, 12); glNormal3f(0, -1, 0); glVertex2f(12, 12); glVertex2f(12, -12); glEnd();
        glPopMatrix();
        glPushAttrib(GL_LIGHTING_BIT | GL_CURRENT_BIT); glDisable(GL_LIGHTING); glNormal3f(0, 1, 0);
        place(220, 260, 1); glBegin(GL_QUADS); corners(12); glEnd(); glPopMatrix();     // not lit
        glPopAttrib();
        glColorMaterial(GL_FRONT, GL_AMBIENT); glColor3f(0.3f, 0.9f, 0.6f); glNormal3f(0, 1, 0);          // the diffuse part keeps the color it had
        place(260, 260, 1); glBegin(GL_QUADS); corners(12); glEnd(); glPopMatrix();
        System.out.println(glIsEnabled(GL_LIGHTING) + " " + glGetError());
        Display.update();
    }
}
