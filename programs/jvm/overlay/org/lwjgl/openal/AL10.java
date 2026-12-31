package org.lwjgl.openal;

import java.nio.*;
import org.lwjgl.Memory;

/** OpenAL 1.1. The work is done in C (src/native_al.c, src/sound.c). */
public final class AL10 {
    private AL10() {}
    public static final int
        AL_NONE = 0, AL_FALSE = 0, AL_TRUE = 1, AL_NO_ERROR = 0, AL_INVALID = -1, AL_SOURCE_TYPE = 0x1027, AL_SOURCE_ABSOLUTE = 0x201, AL_SOURCE_RELATIVE = 0x202,
        AL_CONE_INNER_ANGLE = 0x1001, AL_CONE_OUTER_ANGLE = 0x1002, AL_PITCH = 0x1003, AL_POSITION = 0x1004, AL_DIRECTION = 0x1005, AL_VELOCITY = 0x1006,
        AL_LOOPING = 0x1007, AL_BUFFER = 0x1009, AL_GAIN = 0x100a, AL_MIN_GAIN = 0x100d, AL_MAX_GAIN = 0x100e, AL_ORIENTATION = 0x100f,
        AL_REFERENCE_DISTANCE = 0x1020, AL_ROLLOFF_FACTOR = 0x1021, AL_CONE_OUTER_GAIN = 0x1022, AL_MAX_DISTANCE = 0x1023, AL_CHANNEL_MASK = 0x3000,
        AL_SOURCE_STATE = 0x1010, AL_INITIAL = 0x1011, AL_PLAYING = 0x1012, AL_PAUSED = 0x1013, AL_STOPPED = 0x1014, AL_BUFFERS_QUEUED = 0x1015,
        AL_BUFFERS_PROCESSED = 0x1016, AL_FORMAT_MONO8 = 0x1100, AL_FORMAT_MONO16 = 0x1101, AL_FORMAT_STEREO8 = 0x1102, AL_FORMAT_STEREO16 = 0x1103,
        AL_FREQUENCY = 0x2001, AL_BITS = 0x2002, AL_CHANNELS = 0x2003, AL_SIZE = 0x2004, AL_INVALID_NAME = 0xa001, AL_INVALID_ENUM = 0xa002,
        AL_INVALID_VALUE = 0xa003, AL_INVALID_OPERATION = 0xa004, AL_OUT_OF_MEMORY = 0xa005, AL_VENDOR = 0xb001, AL_VERSION = 0xb002, AL_RENDERER = 0xb003,
        AL_EXTENSIONS = 0xb004, AL_DISTANCE_MODEL = 0xd000, AL_INVERSE_DISTANCE = 0xd001, AL_INVERSE_DISTANCE_CLAMPED = 0xd002;

    public static native int alGetError();
    public static String alGetString(int name) {
        switch (name) {
            case AL_VENDOR: return "MPC-2350";
            case AL_VERSION: return "1.1";
            case AL_RENDERER: return "MPC-2350 VM";
            case AL_EXTENSIONS: return "";
            default: return null;
        }
    }

    public static native int alGenBuffers();
    public static native boolean alIsBuffer(int buffer);
    public static native int alGetBufferi(int buffer, int name);
    public static void alGenBuffers(IntBuffer to) { for (int i = to.position(); i < to.limit(); ++i) to.put(i, alGenBuffers()); }
    private static native void deleteBuffers(int at, int count);
    public static void alDeleteBuffers(IntBuffer buffers) { deleteBuffers(Memory.at(buffers), buffers.remaining()); }
    public static void alDeleteBuffers(int buffer) { alDeleteBuffers(one(buffer)); }
    private static native void data(int buffer, int format, int at, int bytes, int frequency);
    public static void alBufferData(int buffer, int format, ByteBuffer data, int frequency) { data(buffer, format, Memory.at(data), Memory.bytes(data), frequency); }
    public static void alBufferData(int buffer, int format, ShortBuffer data, int frequency) { data(buffer, format, Memory.at(data), Memory.bytes(data), frequency); }
    public static void alBufferData(int buffer, int format, IntBuffer data, int frequency) { data(buffer, format, Memory.at(data), Memory.bytes(data), frequency); }

    public static native int alGenSources();
    public static native boolean alIsSource(int source);
    public static void alGenSources(IntBuffer to) { for (int i = to.position(); i < to.limit(); ++i) to.put(i, alGenSources()); }
    private static native void deleteSources(int at, int count);
    public static void alDeleteSources(IntBuffer sources) { deleteSources(Memory.at(sources), sources.remaining()); }
    public static void alDeleteSources(int source) { alDeleteSources(one(source)); }
    public static native int alGetSourcei(int source, int name);
    public static native float alGetSourcef(int source, int name);
    public static native void alSourcef(int source, int name, float value);
    public static native void alSourcei(int source, int name, int value);
    public static native void alSource3f(int source, int name, float x, float y, float z);
    public static void alSource(int source, int name, FloatBuffer v) { Memory.at(v, 3); int p = v.position(); alSource3f(source, name, v.get(p), v.get(p + 1), v.get(p + 2)); }

    private static native void command(int source, int what);
    public static void alSourcePlay(int source) { command(source, 0); }
    public static void alSourceStop(int source) { command(source, 1); }
    public static void alSourcePause(int source) { command(source, 2); }
    public static void alSourceRewind(int source) { command(source, 3); }
    private static void commands(IntBuffer sources, int what) { for (int i = sources.position(); i < sources.limit(); ++i) command(sources.get(i), what); }
    public static void alSourcePlay(IntBuffer sources) { commands(sources, 0); }
    public static void alSourceStop(IntBuffer sources) { commands(sources, 1); }
    public static void alSourcePause(IntBuffer sources) { commands(sources, 2); }
    public static void alSourceRewind(IntBuffer sources) { commands(sources, 3); }

    private static native void queue(int source, int at, int count);
    private static native void unqueue(int source, int at, int count);
    public static void alSourceQueueBuffers(int source, IntBuffer buffers) { queue(source, Memory.at(buffers), buffers.remaining()); }
    public static void alSourceQueueBuffers(int source, int buffer) { alSourceQueueBuffers(source, one(buffer)); }
    public static void alSourceUnqueueBuffers(int source, IntBuffer to) { unqueue(source, Memory.at(to), to.remaining()); }
    public static int alSourceUnqueueBuffers(int source) { IntBuffer b = one(0); alSourceUnqueueBuffers(source, b); return b.get(0); }

    private static native void listen(int name, float a, float b, float c, float d, float e, float f);
    public static void alListenerf(int name, float value) { listen(name == AL_GAIN ? name : 0, value, 0, 0, 0, 0, 0); }
    public static void alListener3f(int name, float x, float y, float z) { listen(name == AL_GAIN || name == AL_ORIENTATION ? 0 : name, x, y, z, 0, 0, 0); }
    public static void alListener(int name, FloatBuffer v) {
        Memory.at(v, name == AL_ORIENTATION ? 6 : 3);
        int p = v.position();
        if (name == AL_ORIENTATION) listen(name, v.get(p), v.get(p + 1), v.get(p + 2), v.get(p + 3), v.get(p + 4), v.get(p + 5));
        else alListener3f(name, v.get(p), v.get(p + 1), v.get(p + 2));
    }

    private static IntBuffer one(int value) { IntBuffer b = ByteBuffer.allocateDirect(4).order(ByteOrder.nativeOrder()).asIntBuffer(); b.put(0, value); return b; }
}
