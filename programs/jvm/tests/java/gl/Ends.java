import org.lwjgl.opengl.Display;
import org.lwjgl.opengl.GL11;
/** Prints around a window that ends in different ways. */
public class Ends {
    static void picture(float green) { GL11.glClearColor(0, green, 1, 0); GL11.glClear(GL11.GL_COLOR_BUFFER_BIT); Display.update(); }
    public static void main(String[] args) throws Exception {
        System.out.println("before");
        Display.create();
        System.out.println("during");
        for (int i = 0; i < 2; i++) { picture(i); Thread.sleep(300); }
        if (args[0].equals("throw")) throw new IllegalStateException("thrown");
        if (args[0].equals("exit")) System.exit(3);
        if (args[0].equals("wait")) for (;;) { picture(1); Thread.sleep(10); }
        Display.destroy();
        try { GL11.glClear(GL11.GL_COLOR_BUFFER_BIT); } catch (RuntimeException e) { System.out.println(e.getMessage()); }
        System.out.println("after");
        Thread.sleep(300);
        Display.create();
        picture(0);
        Display.destroy();
    }
}
