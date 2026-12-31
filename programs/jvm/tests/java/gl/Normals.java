import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** The same half-lit square with normals as floats, shorts, ints and bytes: above drawn at once, below from a list. */
public class Normals {
    static void put(ByteBuffer n, int kind, float f) {
        if (kind == 0) n.putFloat(f); else if (kind == 1) n.putShort((short) (f * 32767)); else if (kind == 2) n.putInt((int) (f * 2147483647.0)); else n.put((byte) (f * 127));
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        glMatrixMode(GL_PROJECTION); glOrtho(0, 640, 480, 0, -1, 1); glMatrixMode(GL_MODELVIEW);
        glClear(GL_COLOR_BUFFER_BIT);
        FloatBuffer way = BufferUtils.createFloatBuffer(4);
        way.put(0).put(0).put(1).put(0).flip();
        glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glLight(GL_LIGHT0, GL_POSITION, way);
        glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_NORMAL_ARRAY);
        int[] types = {GL_FLOAT, GL_SHORT, GL_INT, GL_BYTE}, x = {0, 0, 60, 60}, y = {0, 60, 60, 0};
        for (int kind = 0; kind < 4; kind++) {
            ByteBuffer n = BufferUtils.createByteBuffer(64);
            FloatBuffer v = BufferUtils.createFloatBuffer(12);
            for (int i = 0; i < 4; i++) {
                v.put(kind * 80 + x[i]).put(y[i]).put(0);
                for (int c = 0; c < 3; c++) put(n, kind, c == 2 ? 0.5f : 0);
            }
            n.flip(); v.flip();
            glVertexPointer(3, 0, v); glNormalPointer(types[kind], 0, n);
            glDrawArrays(GL_QUADS, 0, 4);
            int list = glGenLists(1);
            glNewList(list, GL_COMPILE); glDrawArrays(GL_QUADS, 0, 4); glEndList();
            glTranslatef(0, 100, 0); glCallList(list); glTranslatef(0, -100, 0);
        }
        System.out.println(glGetError());
        Display.update();
    }
}
