import org.lwjgl.input.*;
import org.lwjgl.opengl.Display;
/** Two windows. What happened before the second one is not for it. */
public class Twice {
    public static void main(String[] args) throws Exception {
        for (int i = 0; i < 2; i++) {
            Display.create();
            for (int n = 0; n < 5; n++) Display.update();
            while (Keyboard.next()) System.out.println(i + " key " + Keyboard.getEventKey() + " " + Keyboard.getEventKeyState());
            while (Mouse.next()) System.out.println(i + " mouse " + Mouse.getEventButton() + " " + Mouse.getEventButtonState());
            System.out.println(i + " " + Keyboard.isKeyDown(Keyboard.KEY_A) + " " + Mouse.isButtonDown(0));
            Display.destroy();
            Thread.sleep(1000);
        }
    }
}
