import java.nio.*;
import org.lwjgl.openal.*;
import static org.lwjgl.openal.AL10.*;

public class Queue {
    static int s;
    public static void main(String[] args) throws Exception {
        AL.create();
        s = alGenSources();
        int[] b = new int[5];
        for (int i = 0; i < 5; ++i) b[i] = Sound.buffer(400, 8000, 800, 1, 2);
        say("new");
        alSourceQueueBuffers(s, Sound.ints(b[0], b[1], b[2]));
        say("three queued");
        alSourcePlay(s);
        say("playing");
        Sound.until(s, AL_BUFFERS_PROCESSED, 1);
        say("one played");
        IntBuffer back = Sound.ints(0, 0);
        alSourceUnqueueBuffers(s, back);
        System.out.println("two back: " + alGetError() + " " + back.get(0) + " " + back.get(1));
        System.out.println(alSourceUnqueueBuffers(s) == b[0]);
        alSourceQueueBuffers(s, b[3]);
        say("taken back, one more");
        alSourcePause(s);
        say("paused");
        alSourceQueueBuffers(s, b[4]);
        Sound.rest(200);
        say("still paused");
        alSourcePlay(s);
        Sound.until(s, AL_SOURCE_STATE, AL_STOPPED);
        say("all played");
        Sound.rest(60);
        alSourceRewind(s);
        say("rewound");
        alSourcePlay(s);
        Sound.until(s, AL_BUFFERS_PROCESSED, 2);
        alSourceStop(s);
        say("stopped");
        while (alGetSourcei(s, AL_BUFFERS_QUEUED) > 0) System.out.println(alSourceUnqueueBuffers(s) - b[0]);
        say("empty");
        alSourcePlay(s);
        say("nothing to play");
        alSourcei(s, AL_BUFFER, b[0]);
        alSourcei(s, AL_LOOPING, AL_TRUE);
        alSourcePlay(s);
        Sound.rest(350);
        say("round and round");
        alSourcei(s, AL_LOOPING, AL_FALSE);
        Sound.until(s, AL_SOURCE_STATE, AL_STOPPED);
        say("once more and over");
        System.out.println(alGetError());
        alSourcei(s, AL_BUFFER, 0);
        alSourceQueueBuffers(s, Sound.ints(b[0], b[1], b[2]));
        alSourcePlay(s);
        Sound.until(s, AL_BUFFERS_PROCESSED, 1);
        alSourcei(s, AL_LOOPING, AL_TRUE);
        Sound.rest(250);
        say("the queue again and again");
        alSourceUnqueueBuffers(s);
        System.out.println("one back: " + alGetError() + " " + (alGetSourcei(s, 0x1025) < 2400));
        say("nothing taken");
        alSourceStop(s);
        alSourcei(s, AL_LOOPING, AL_FALSE);
        say("no loop");
        AL.destroy();
    }
    static void say(String what) {
        String[] states = {"initial", "playing", "paused", "stopped"};
        System.out.println(what + ": " + states[alGetSourcei(s, AL_SOURCE_STATE) - AL_INITIAL] + ", " + alGetSourcei(s, AL_BUFFERS_QUEUED) + " queued, " + alGetSourcei(s, AL_BUFFERS_PROCESSED) + " processed");
    }
}
