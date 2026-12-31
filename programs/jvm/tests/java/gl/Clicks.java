import org.lwjgl.input.Mouse;
import org.lwjgl.opengl.Display;
/** A click with a long way of the mouse before and after it, all within one picture. */
public class Clicks {
    public static void main(String[] args) throws Exception {
        Display.create();
        int x = 0, y = 0;
        for (int i = 0; i < 3; i++) {
            Display.update();
            while (Mouse.next()) {
                x += Mouse.getEventDX(); y += Mouse.getEventDY();
                if (Mouse.getEventButton() >= 0) System.out.println("button " + Mouse.getEventButtonState() + " at " + Mouse.getEventX() + " " + Mouse.getEventY());
            }
        }
        System.out.println("way " + x + " " + y + " to " + Mouse.getX() + " " + Mouse.getY());
    }
}
