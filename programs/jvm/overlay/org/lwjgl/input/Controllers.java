package org.lwjgl.input;

import org.lwjgl.LWJGLException;

/** There are none. */
public class Controllers {
    public static void create() throws LWJGLException {}
    public static void destroy() {}
    public static int getControllerCount() { return 0; }
    public static boolean next() { return false; }
    public static void poll() {}
}
