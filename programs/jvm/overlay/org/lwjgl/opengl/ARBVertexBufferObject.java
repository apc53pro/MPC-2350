package org.lwjgl.opengl;

import java.nio.*;

/** Not there, as ContextCapabilities says: each method throws what LWJGL throws then. */
public final class ARBVertexBufferObject {
    private ARBVertexBufferObject() {}
    private static RuntimeException missing() { return new IllegalStateException("Function is not supported"); }
    public static void glBindBufferARB(int target, int buffer) { throw missing(); }
    public static void glBufferDataARB(int target, ByteBuffer data, int usage) { throw missing(); }
    public static void glGenBuffersARB(IntBuffer buffers) { throw missing(); }
    public static void glDeleteBuffersARB(IntBuffer buffers) { throw missing(); }
}
