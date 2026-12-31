import org.lwjgl.openal.*;
import static org.lwjgl.openal.AL10.*;

/** Each line of what it prints is one sound: how loud and where. */
public class Places {
    static int mono, two;
    public static void main(String[] args) throws Exception {
        AL.create();
        mono = Sound.buffer(1000, 48000, 4800, 1, 2);
        two = Sound.buffer(1000, 48000, 4800, 2, 2);
        for (float d : new float[] {0, 1, 4, 16}) for (float r : new float[] {1, 0.5f}) play(mono, 1, 1, r, 0, 0, -d, false);
        play(mono, 1, 1, 1, 1, 0, 0, false);
        play(mono, 1, 1, 1, -1, 0, 0, false);
        play(mono, 1, 1, 1, 0, 0, 2, false);
        play(mono, 1, 1, 1, 3, 0, -3, false);
        play(mono, 0.5f, 0.5f, 1, 0, 0, 0, false);
        play(two, 0.5f, 1, 1, 9, 0, 0, false);
        play(mono, 1, 1, 0, 100, 0, 0, false);
        alListener(AL_POSITION, Sound.three(10, 5, 10));
        play(mono, 1, 1, 1, 10, 5, 8, false);
        play(mono, 1, 1, 1, 2, 0, 0, true);
        alListener(AL_POSITION, Sound.three(0, 0, 0));
        alListener(AL_ORIENTATION, Sound.three(1, 0, 0, 0, 1, 0));        // the listener looks to the right
        play(mono, 1, 1, 1, 0, 0, 1, false);
        play(mono, 1, 1, 1, 1, 0, 0, false);
        System.out.println("end " + alGetError());
    }                                       // and AL.destroy() is forgotten
    static void play(int buffer, float gain, float all, float rolloff, float x, float y, float z, boolean relative) throws Exception {
        int s = alGenSources();
        System.out.println((buffer == two) + " " + gain + " " + all + " " + rolloff + " " + x + " " + y + " " + z + " " + relative);
        alListenerf(AL_GAIN, all);
        alSourcei(s, AL_BUFFER, buffer);
        alSourcef(s, AL_GAIN, gain);
        alSourcef(s, AL_ROLLOFF_FACTOR, rolloff);
        alSourcei(s, AL_SOURCE_RELATIVE, relative ? AL_TRUE : AL_FALSE);
        alSource(s, AL_POSITION, Sound.three(x, y, z));
        alSourcePlay(s);
        Sound.until(s, AL_SOURCE_STATE, AL_STOPPED);
        Sound.rest(40);
        alDeleteSources(Sound.ints(s));
    }
}
