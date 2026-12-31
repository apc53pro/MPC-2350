import org.lwjgl.input.*;
import org.lwjgl.opengl.Display;
/** Keys that repeat, and keys during a frame that takes long. */
public class Held {
    static void print(String when) {
        while (Keyboard.next()) System.out.println(when + " " + Keyboard.getKeyName(Keyboard.getEventKey()) + " " + Keyboard.getEventKeyState() + " " + (int) Keyboard.getEventCharacter() + (Keyboard.isRepeatEvent() ? " again" : ""));
        while (Mouse.next()) System.out.println(when + " button " + Mouse.getEventButton() + " " + Mouse.getEventButtonState());
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        Display.update();
        print("plain");
        Keyboard.enableRepeatEvents(true);
        System.out.println(Keyboard.areRepeatEventsEnabled());
        Display.update();
        print("repeats");
        Keyboard.enableRepeatEvents(false);
        if (args.length == 0) return;
        long end = System.nanoTime() + 6000000000L;
        int n = 0;
        while (System.nanoTime() < end) n++;                // no picture, and no question for input
        Display.processMessages();
        print("long");
        System.out.println(Keyboard.isKeyDown(Keyboard.KEY_W) + " " + Mouse.isButtonDown(0) + " " + Mouse.getX() + " " + Mouse.getY());
    }
}
