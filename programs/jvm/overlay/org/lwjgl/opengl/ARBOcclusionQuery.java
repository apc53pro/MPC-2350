package org.lwjgl.opengl;

import java.nio.*;

/** Not there, as ContextCapabilities says: each method throws what LWJGL throws then. */
public final class ARBOcclusionQuery {
    private ARBOcclusionQuery() {}
    private static RuntimeException missing() { return new IllegalStateException("Function is not supported"); }
    public static void glBeginQueryARB(int target, int id) { throw missing(); }
    public static void glEndQueryARB(int target) { throw missing(); }
    public static void glGenQueriesARB(IntBuffer ids) { throw missing(); }
    public static void glGetQueryObjectuARB(int id, int name, IntBuffer v) { throw missing(); }
}
