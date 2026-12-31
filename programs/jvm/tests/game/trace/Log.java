package org.lwjgl;

import java.io.*;
import java.nio.Buffer;

/**
 * Writes down the calls of the start and of the 31st frame.
 * Left out is what depends on the clock or on dice: the turning panorama's angles, the size and length of the yellow text, and the
 * animated textures, which change when a game tick falls into the frame. So a texture is noted where it is drawn, not where it is bound.
 */
public class Log {
    public static int lists, textures, frames;
    private static StringBuilder now = new StringBuilder();
    private static Object bound;
    private static final PrintStream out;
    static { try { out = new PrintStream(System.getProperty("log"), "UTF-8"); } catch (IOException e) { throw new Error(e); } }

    public static synchronized void call(String name, Object... a) {
        if (name.startsWith("Keyboard") || name.startsWith("Mouse") || frames > 0 && frames < 31 && !name.endsWith("glBindTexture")) return;
        String method = name.substring(name.indexOf('.') + 1);
        if (method.equals("glBindTexture")) { bound = a[1]; return; }
        if (method.equals("glTexSubImage2D") && frames > 0) return;
        boolean dice = method.equals("glRotatef") || method.equals("glScalef") || method.equals("glCallLists") || method.equals("glTranslatef") && (Float) a[0] <= 0;
        now.append(method);
        for (Object o : a) {
            now.append(' ');
            if (o instanceof Buffer) now.append(dice ? "<#>" : "<" + ((Buffer) o).remaining() + ">");
            else if (o instanceof Float || o instanceof Double) now.append(dice ? "#" : String.format("%.4f", ((Number) o).doubleValue()));
            else now.append(o instanceof Number || o instanceof Boolean || o instanceof String || o == null ? o : o.getClass().getSimpleName());
        }
        if (method.equals("glDrawArrays") || method.startsWith("glTex") || method.startsWith("glCallList") || method.startsWith("glCopy")) now.append(" on ").append(bound);
        now.append('\n');
    }
    public static synchronized void frame(String what) {
        if (frames == 0 || frames == 31) out.print(now);
        if (frames == 31) { out.close(); System.exit(0); }
        now = new StringBuilder();
        ++frames;
    }
}
