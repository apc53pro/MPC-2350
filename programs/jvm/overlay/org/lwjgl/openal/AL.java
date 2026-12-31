package org.lwjgl.openal;

import org.lwjgl.LWJGLException;

public final class AL {
    private AL() {}
    private static native boolean open();
    private static native void close();
    public static native boolean isCreated();
    public static void create() throws LWJGLException {
        if (isCreated()) throw new IllegalStateException("Only one OpenAL context may be instantiated at any one time.");
        if (!open()) throw new LWJGLException("There is no sound device");
    }
    public static void create(String device, int frequency, int refresh, boolean synchronous) throws LWJGLException { create(); }
    public static void destroy() { if (isCreated()) close(); }
}
