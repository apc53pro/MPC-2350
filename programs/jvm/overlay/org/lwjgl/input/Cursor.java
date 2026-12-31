package org.lwjgl.input;

import java.nio.IntBuffer;
import org.lwjgl.LWJGLException;

/** The arrow keeps its shape. */
public class Cursor {
    public Cursor(int width, int height, int x, int y, int images, IntBuffer pictures, IntBuffer delays) throws LWJGLException {}
    public static int getCapabilities() { return 0; }
    public static int getMinCursorSize() { return 1; }
    public static int getMaxCursorSize() { return 32; }
    public void destroy() {}
}
