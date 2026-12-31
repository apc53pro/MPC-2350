import org.lwjgl.input.*;
import org.lwjgl.opengl.*;
/** In each picture: what happened to keys and buttons, and which of W, A and the left button are down. */
public class Latch {
    static void pictures(int first, int last) {
        for (int i = first; i <= last; i++) {
            StringBuilder s = new StringBuilder().append(i).append(':');
            while (Keyboard.next()) s.append(' ').append(Keyboard.getKeyName(Keyboard.getEventKey())).append(Keyboard.getEventKeyState() ? Keyboard.isRepeatEvent() ? '=' : '+' : '-');
            while (Mouse.next()) if (Mouse.getEventButton() >= 0) s.append(" button").append(Mouse.getEventButtonState() ? '+' : '-');
            s.append(" |").append(Keyboard.isKeyDown(Keyboard.KEY_W) ? " W" : "").append(Keyboard.isKeyDown(Keyboard.KEY_A) ? " A" : "").append(Mouse.isButtonDown(0) ? " button" : "");
            System.out.println(s);
            Display.update();
        }
    }
    public static void main(String[] args) throws Exception {
        Display.create();
        Keyboard.enableRepeatEvents(args.length > 0);
        pictures(0, 19);
        Display.destroy();
        Display.create();
        pictures(20, 23);
    }
}
