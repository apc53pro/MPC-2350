package org.lwjgl.opengl;

public final class Util {
    private Util() {}
    public static void checkGLError() { int e = GL11.glGetError(); if (e != 0) throw new OpenGLException(e); }
    public static String translateGLErrorString(int e) {
        switch (e) {
            case 0: return "No error";
            case 0x500: return "Invalid enum";
            case 0x501: return "Invalid value";
            case 0x502: return "Invalid operation";
            case 0x503: return "Stack overflow";
            case 0x504: return "Stack underflow";
            case 0x505: return "Out of memory";
            default: return null;
        }
    }
}
