import java.nio.*;
import org.lwjgl.BufferUtils;
import org.lwjgl.openal.AL;
import org.lwjgl.opengl.*;
import static org.lwjgl.opengl.GL11.*;
/** What goes wrong becomes an exception or an error number, and drawing goes on. */
public class Wrong {
    interface Call { void run() throws Exception; }
    static void say(String what, Call c) {
        String s = "nothing thrown";
        try { c.run(); } catch (Exception e) { s = e.toString(); }
        System.out.println(what + ": " + s + (Display.isCreated() ? ", error " + Integer.toHexString(glGetError()) : ""));
    }
    public static void main(String[] args) throws Exception {
        say("early", () -> glEnable(GL_BLEND));
        say("early update", () -> Display.update());
        Display.create();
        say("twice", () -> Display.create());
        say("small", () -> glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, BufferUtils.createByteBuffer(1023)));
        say("no texture", () -> glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, BufferUtils.createByteBuffer(4)));
        say("on the heap", () -> glVertexPointer(3, 0, FloatBuffer.allocate(9)));
        FloatBuffer v = BufferUtils.createFloatBuffer(9);
        glVertexPointer(3, 0, v); glEnableClientState(GL_VERTEX_ARRAY);
        say("enough", () -> glDrawArrays(GL_TRIANGLES, 0, 3));
        say("too many", () -> glDrawArrays(GL_TRIANGLES, 0, 4));
        say("matrix", () -> glGetFloat(GL_MODELVIEW_MATRIX, BufferUtils.createFloatBuffer(15)));
        say("stack", () -> { for (int i = 0; i < 40; i++) glPushMatrix(); });
        say("empty stack", () -> { for (int i = 0; i < 40; i++) glPopMatrix(); });
        say("unknown", () -> glEnable(12345));
        say("mode", () -> glDrawArrays(77, 0, 3));
        say("offset", () -> glVertexPointer(3, GL_FLOAT, 0, 0L));
        say("later function", () -> GL13.glActiveTexture(GL13.GL_TEXTURE0));
        say("sound", () -> AL.create());
        say("end", () -> glEndList());
        say("side", () -> glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 100, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null));
        glColor3f(0, 1, 0); glRectf(-1, -1, 1, 1);
        Display.update();
    }
}
