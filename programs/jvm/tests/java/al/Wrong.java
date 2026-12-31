import java.nio.*;
import org.lwjgl.openal.*;
import static org.lwjgl.openal.AL10.*;

public class Wrong {
    static void error(String what) { System.out.println(what + ": " + Integer.toHexString(alGetError())); }
    public static void main(String[] args) throws Exception {
        try { alGenSources(); } catch (IllegalStateException e) { System.out.println(e.getMessage()); }
        AL.create();
        try { AL.create(); } catch (IllegalStateException e) { System.out.println(e.getMessage()); }
        alSourcePlay(7); error("no such source");
        alSourcei(0, AL_LOOPING, 1); alSourcef(1, AL_GAIN, 1); error("twice");
        error("again");
        int s = alGenSources(), t = alGenSources(), b = Sound.buffer(500, 8000, 4000, 1, 2), c = Sound.buffer(500, 22050, 400, 2, 1);
        System.out.println(alIsSource(s) + " " + alIsSource(t + 1) + " " + alIsBuffer(b) + " " + alIsBuffer(c + 1) + " " + (s != t) + " " + (b != c));
        alSourcef(s, AL_GAIN, -1); error("gain");
        alSourcef(s, AL_PITCH, 0); error("pitch");
        alSourcef(s, 77, 1); error("name of a number");
        alSourcei(s, AL_LOOPING, 2); error("looping");
        alSourcei(s, AL_BUFFER, 99); error("buffer");
        alListenerf(AL_PITCH, 1); error("listener");
        alListenerf(AL_GAIN, Float.NaN); error("listener's gain");
        alBufferData(b, 0x1234, Sound.tone(1, 100, 100, 1, 2), 8000); error("format");
        alBufferData(b, AL_FORMAT_STEREO16, (ByteBuffer) Sound.tone(1, 100, 100, 1, 2).limit(6), 8000); error("part of a frame");
        alBufferData(c + 1, AL_FORMAT_MONO16, Sound.tone(1, 100, 100, 1, 2), 8000); error("no such buffer");
        try { alBufferData(b, AL_FORMAT_MONO16, ByteBuffer.allocate(4), 8000); } catch (IllegalArgumentException e) { System.out.println(e.getMessage()); }
        try { alSource(s, AL_POSITION, Sound.three(1, 2)); } catch (IllegalArgumentException e) { System.out.println(e.getMessage()); }
        System.out.println(alGetBufferi(c, AL_FREQUENCY) + " " + alGetBufferi(c, AL_BITS) + " " + alGetBufferi(c, AL_CHANNELS) + " " + alGetBufferi(c, AL_SIZE));
        alSourceQueueBuffers(t, Sound.ints(b, c)); error("two formats");
        System.out.println(alGetSourcei(t, AL_BUFFERS_QUEUED));
        alSourcei(s, AL_BUFFER, b);
        alSourceQueueBuffers(s, b); error("queue at a source with a buffer");
        alSourcei(s, AL_LOOPING, AL_TRUE);
        alSourcePlay(s); error("play");
        alSourcei(s, AL_BUFFER, 0); error("buffer of a playing source");
        alDeleteBuffers(Sound.ints(c, b)); error("delete a playing buffer");
        System.out.println(alIsBuffer(c));
        alBufferData(b, AL_FORMAT_MONO16, Sound.tone(1, 100, 100, 1, 2), 8000); error("new data for a playing buffer");
        Sound.rest(50);
        alDeleteSources(Sound.ints(s, 60)); error("delete one that is not there");
        System.out.println(alGetSourcei(s, AL_SOURCE_STATE) == AL_PLAYING);
        alDeleteSources(s); error("delete a playing source");
        System.out.println(alIsSource(s));
        alDeleteBuffers(Sound.ints(b, 0, c)); error("delete");
        System.out.println(alIsBuffer(b) + " " + alIsBuffer(c));
        int most = 0;
        while (alGenSources() != 0) ++most;
        error(most + " more sources");
        AL.destroy();
        System.out.println(AL.isCreated());
        AL.create();
        s = alGenSources();
        b = Sound.buffer(500, 8000, 8000, 1, 2);
        alSourcei(s, AL_BUFFER, b);
        alSourcei(s, AL_LOOPING, AL_TRUE);
        alSourcePlay(s);
        error("a sound at the end");
        Sound.rest(200);
    }
}
