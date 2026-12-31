import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import org.lwjgl.util.glu.GLU;
import static org.lwjgl.opengl.GL11.*;
/** What the game does not use, and many other programs do. */
public class Extras {
    static void box(int x, int y) { glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2i(x, y); glTexCoord2f(0, 1); glVertex2i(x, y + 20); glTexCoord2f(1, 1); glVertex2i(x + 20, y + 20); glTexCoord2f(1, 0); glVertex2i(x + 20, y); glEnd(); }
    static void slope(int x, float z) { glBegin(GL_QUADS); glVertex3f(x, 0, 0); glVertex3f(x, 20, 0); glVertex3f(x + 20, 20, z); glVertex3f(x + 20, 0, z); glEnd(); }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1); glMatrixMode(GL_MODELVIEW);
        glClear(GL_COLOR_BUFFER_BIT);
        glColor3f(1, 0, 0); glLineWidth(3);
        glPushAttrib(GL_CURRENT_BIT | GL_ENABLE_BIT);
        glColor3f(0, 1, 0); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); glLineWidth(5);
        glPopAttrib();
        box(0, 0);                                                      // red again, and what was not kept stays: the line's width, the function
        System.out.println(glIsEnabled(GL_BLEND) + " " + glGetFloat(GL_LINE_WIDTH) + " " + glGetInteger(GL_BLEND_DST) + " " + glGetError());
        for (int i = 0; i < 20; i++) glPopAttrib();
        System.out.print(Integer.toHexString(glGetError()));
        for (int i = 0; i < 20; i++) glPushAttrib(GL_ALL_ATTRIB_BITS);
        System.out.println(" " + Integer.toHexString(glGetError()));
        int t = glGenTextures();
        glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t);
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 464, 16, 16, 0);  // the red corner
        glColor3f(0, 0, 1);
        box(30, 0);                                                     // red * blue is black
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE); box(60, 0);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        System.out.println(glIsTexture(t) + " " + glIsTexture(t + 1) + " " + glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH));
        ByteBuffer back = BufferUtils.createByteBuffer(16 * 16 * 4);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, back);
        System.out.println(Integer.toHexString(back.getInt(0)) + " " + Integer.toHexString(back.getInt(1020)));
        ByteBuffer odd = BufferUtils.createByteBuffer(3 * 5 * 3);       // 3 x 5 pixels, green
        for (int i = 0; i < 45; i++) odd.put(i, (byte) (i % 3 == 1 ? 255 : 0));
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        System.out.println(GLU.gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGB8, 3, 5, GL_RGB, GL_UNSIGNED_BYTE, odd) + " " + glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH) + " " + glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT));
        glColor3f(1, 1, 1); box(90, 0);
        glDisable(GL_TEXTURE_2D);
        ByteBuffer v = BufferUtils.createByteBuffer(3 * 16);
        int[] places = {120, 0, 120, 20, 140, 20};
        for (int i = 0; i < 3; i++) v.putInt(0xffffff00).putFloat(places[2 * i]).putFloat(places[2 * i + 1]).putFloat(0);
        v.flip();
        glInterleavedArrays(GL_C4UB_V3F, 0, v);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        FloatBuffer m = BufferUtils.createFloatBuffer(16), p = BufferUtils.createFloatBuffer(16), to = BufferUtils.createFloatBuffer(3);
        IntBuffer view = BufferUtils.createIntBuffer(16);
        glGetFloat(GL_MODELVIEW_MATRIX, m); glGetFloat(GL_PROJECTION_MATRIX, p); glGetInteger(GL_VIEWPORT, view);
        GLU.gluProject(100, 80, 0, m, p, view, to);
        System.out.println(to.get(0) + " " + to.get(1) + " " + to.get(2) + " " + glGetError());
        glDisableClientState(GL_COLOR_ARRAY); glEnable(GL_DEPTH_TEST); glClear(GL_DEPTH_BUFFER_BIT); glDepthFunc(GL_LESS); glEnable(GL_POLYGON_OFFSET_FILL);
        for (int i = 0; i < 3; i++) {                                   // nearer, farther, and nearer on a slope
            glPolygonOffset(0, 0); glColor3f(0, 1, 0); slope(150 + 40 * i, i == 2 ? 0.9f : 0);
            float by = i == 1 ? 3 : -3;
            glPolygonOffset(by, by); glDepthFunc(i == 1 ? GL_LEQUAL : GL_LESS); glColor3f(1, 0, 0); slope(150 + 40 * i, i == 2 ? 0.9f : 0);
        }
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); glStencilFunc(GL_ALWAYS, 1, 1); glDepthRange(0, 1);     // said once each
        Display.update();
    }
}
