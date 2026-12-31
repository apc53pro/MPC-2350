package org.lwjgl.opengl;

import java.nio.*;

/** Not there, as ContextCapabilities says: each method throws what LWJGL throws then. */
public final class GL13 {
    private GL13() {}
    public static final int GL_TEXTURE0 = 0x84c0, GL_TEXTURE1 = 0x84c1;
    private static RuntimeException missing() { return new IllegalStateException("Function is not supported"); }
    public static void glActiveTexture(int texture) { throw missing(); }
    public static void glClientActiveTexture(int texture) { throw missing(); }
    public static void glMultiTexCoord2f(int texture, float s, float t) { throw missing(); }
}
