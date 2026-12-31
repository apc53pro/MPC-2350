package org.lwjgl.opengl;

public final class GLContext {
    private static final ContextCapabilities all = new ContextCapabilities();
    private GLContext() {}
    public static ContextCapabilities getCapabilities() {
        if (!Display.isCreated()) throw new RuntimeException("No OpenGL context found in the current thread.");
        return all;
    }
}
