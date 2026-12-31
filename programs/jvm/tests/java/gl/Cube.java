import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import org.lwjgl.util.glu.GLU;
import static org.lwjgl.opengl.GL11.*;
/** Depth and perspective: two cubes that go through each other, from vertex arrays. The back of each is drawn last. */
public class Cube {
    static final float[][] FACES = {{1, 1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1}, {1, 1, -1, 1, 1, 1, 1, -1, 1, 1, -1, -1}, {1, 1, -1, -1, 1, -1, -1, 1, 1, 1, 1, 1},
        {-1, 1, 1, -1, 1, -1, -1, -1, -1, -1, -1, 1}, {-1, -1, 1, -1, -1, -1, 1, -1, -1, 1, -1, 1}, {-1, 1, -1, 1, 1, -1, 1, -1, -1, -1, -1, -1}};
    static final int[] COLORS = {0xff0000ff, 0xff00ff00, 0xffff0000, 0xff00ffff, 0xffff00ff, 0xffffff00};
    public static void main(String[] args) throws Exception {
        Display.create();
        ByteBuffer all = BufferUtils.createByteBuffer(24 * 16);
        for (int f = 0; f < 6; f++) for (int v = 0; v < 4; v++) { for (int k = 0; k < 3; k++) all.putFloat(FACES[f][3 * v + k]); all.putInt(COLORS[f]); }
        all.flip();
        glMatrixMode(GL_PROJECTION); GLU.gluPerspective(60, 640f / 480, 0.1f, 100); glMatrixMode(GL_MODELVIEW);
        glEnable(GL_DEPTH_TEST);
        glVertexPointer(3, GL_FLOAT, 16, all); all.position(12); glColorPointer(4, true, 16, all);
        glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY);
        for (int turn = 0; turn < 2; turn++) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            if (turn == 1) { glEnable(GL_CULL_FACE); glDepthMask(false); glDisable(GL_DEPTH_TEST); }     // one cube without depth: only its front
            for (int i = 0; i < 2 - turn; i++) {
                glPushMatrix();
                glTranslatef(i * 1.2f, 0, -6);
                glRotatef(30, 1, 0, 0); glRotatef(-40, 0, 1, 0);
                glDrawArrays(GL_QUADS, 0, 24);
                glPopMatrix();
            }
            Display.update();
        }
        FloatBuffer m = BufferUtils.createFloatBuffer(16), p = BufferUtils.createFloatBuffer(16), to = BufferUtils.createFloatBuffer(3);
        IntBuffer view = BufferUtils.createIntBuffer(16);
        glTranslatef(1, 2, -6);
        glGetFloat(GL_MODELVIEW_MATRIX, m); glGetFloat(GL_PROJECTION_MATRIX, p); glGetInteger(GL_VIEWPORT, view);
        GLU.gluUnProject(320, 240, 1, m, p, view, to);
        System.out.println(glGetError() + " " + Math.round(to.get(0) * 10) + " " + Math.round(to.get(1) * 10) + " " + Math.round(to.get(2)));
    }
}
