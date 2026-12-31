import java.nio.*;
import org.lwjgl.openal.*;
import static org.lwjgl.openal.AL10.*;

/** What the test programs share. */
final class Sound {
    static ByteBuffer tone(double pitch, int hz, int frames, int sides, int bytes) {
        ByteBuffer b = ByteBuffer.allocateDirect(frames * sides * bytes).order(ByteOrder.nativeOrder());
        for (int i = 0; i < frames; ++i) for (int k = 0; k < sides; ++k) {
            double v = Math.sin(2 * Math.PI * pitch * i / hz) * 0.5;
            if (bytes == 1) b.put((byte) Math.round(128 + v * 127)); else b.putShort((short) Math.round(v * 32767));
        }
        b.flip();
        return b;
    }
    static int buffer(double pitch, int hz, int frames, int sides, int bytes) {
        int n = alGenBuffers();
        alBufferData(n, AL_FORMAT_MONO8 + 2 * (sides - 1) + bytes - 1, tone(pitch, hz, frames, sides, bytes), hz);
        return n;
    }
    static void rest(int ms) throws Exception { Thread.sleep(ms); }
    static void until(int source, int name, int value) throws Exception {
        for (int i = 0; alGetSourcei(source, name) != value; ++i) { if (i == 2000) throw new Exception("still " + alGetSourcei(source, name)); rest(5); }
    }
    static FloatBuffer three(float... v) { FloatBuffer b = ByteBuffer.allocateDirect(4 * v.length).order(ByteOrder.nativeOrder()).asFloatBuffer(); b.put(v).flip(); return b; }
    static IntBuffer ints(int... v) { IntBuffer b = ByteBuffer.allocateDirect(4 * v.length).order(ByteOrder.nativeOrder()).asIntBuffer(); b.put(v).flip(); return b; }
}
