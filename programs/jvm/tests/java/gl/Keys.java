import org.lwjgl.input.*;
import org.lwjgl.opengl.Display;
/** Prints what the keys file does. */
public class Keys {
    public static void main(String[] args) throws Exception {
        Display.create();
        Keyboard.create(); Mouse.create();
        for (int frame = 1; !Display.isCloseRequested(); frame++) {
            Display.update();
            while (Keyboard.next()) System.out.println(frame + " key " + Keyboard.getKeyName(Keyboard.getEventKey()) + " " + Keyboard.getEventKeyState() + " " + (int) Keyboard.getEventCharacter());
            while (Mouse.next()) System.out.println(frame + " mouse " + Mouse.getEventX() + " " + Mouse.getEventY() + " button " + Mouse.getEventButton() + " " + Mouse.getEventButtonState() + " " + Mouse.getEventDWheel());
            if (frame == 3) System.out.println("held " + Keyboard.isKeyDown(Keyboard.KEY_LSHIFT) + " " + Keyboard.isKeyDown(Keyboard.KEY_A) + " " + Mouse.isButtonDown(0) + " " + Mouse.isButtonDown(1) + " " + Mouse.getX() + " " + Mouse.getY() + " " + Mouse.getDX() + " " + Mouse.getDY() + " " + Mouse.getDX());
            if (frame == 4) Mouse.setGrabbed(true);
            if (frame == 5) System.out.println("grabbed " + Mouse.getX() + " " + Mouse.getY() + " " + Mouse.getDX() + " " + Mouse.getDY());
        }
        System.out.println(Keyboard.getKeyIndex("ESCAPE") + " " + Keyboard.getKeyIndex("nothing") + " " + Keyboard.getKeyName(255));
    }
}
