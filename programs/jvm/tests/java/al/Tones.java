import org.lwjgl.openal.*;
import static org.lwjgl.openal.AL10.*;

public class Tones {
    public static void main(String[] args) throws Exception {
        AL.create();
        int s = alGenSources();
        play(s, Sound.buffer(440, 44100, 17640, 1, 2), 1);
        play(s, Sound.buffer(1000, 22050, 8820, 2, 1), 1);
        play(s, Sound.buffer(300, 48000, 28800, 2, 2), 1.5f);
        play(s, Sound.buffer(500, 8000, 1600, 1, 1), 0.5f);
        System.out.println(alGetError());
        AL.destroy();
    }
    static void play(int s, int buffer, float pitch) throws Exception {
        alSourcei(s, AL_BUFFER, buffer);
        alSourcef(s, AL_PITCH, pitch);
        alSourcePlay(s);
        Sound.until(s, AL_SOURCE_STATE, AL_STOPPED);
        Sound.rest(60);
    }
}
