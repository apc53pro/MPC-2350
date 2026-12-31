import java.awt.*;
import java.awt.event.*;
import org.lwjgl.opengl.Display;
/** A window made as the game makes it: too wide for the screen, so it gets the size that there is. */
public class Window {
    static volatile boolean closing;
    public static void main(String[] args) throws Exception {
        Frame frame = new Frame("Game");
        Canvas canvas = new Canvas();
        frame.setLayout(new BorderLayout());
        frame.add(canvas, "Center");
        canvas.setPreferredSize(new Dimension(854, 480));
        System.out.println("before " + canvas.isShowing() + " " + canvas.isDisplayable());
        frame.pack();
        frame.setLocationRelativeTo(null);
        frame.setVisible(true);
        frame.addWindowListener(new WindowAdapter() {
            @Override public void windowClosing(WindowEvent e) { closing = true; System.out.println("closing " + EventQueue.isDispatchThread()); frame.dispose(); }
        });
        System.out.println("shown " + canvas.isShowing() + " " + canvas.getWidth() + " x " + canvas.getHeight() + " at " + canvas.getLocationOnScreen().x + " " + frame.getLocation().x + " " + frame.getTitle());
        System.out.println(Toolkit.getDefaultToolkit().getScreenSize());
        Display.setParent(canvas);
        Display.create();
        System.out.println("display " + Display.getWidth() + " x " + Display.getHeight());
        for (int i = 0; i < 1000 && !closing; i++) { Display.update(); Thread.sleep(5); }
        for (int i = 0; i < 1000 && frame.isDisplayable(); i++) Thread.sleep(5);
        System.out.println("after " + canvas.isShowing() + " " + frame.isDisplayable());
        try { new Button("no").addNotify(); } catch (UnsupportedOperationException e) { System.out.println(e.getMessage()); }
    }
}
