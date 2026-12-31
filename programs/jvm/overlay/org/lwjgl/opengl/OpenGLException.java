package org.lwjgl.opengl;

public class OpenGLException extends RuntimeException {
    private static final long serialVersionUID = 1L;
    public OpenGLException() {}
    public OpenGLException(String message) { super(message); }
    public OpenGLException(int error) { super(Util.translateGLErrorString(error) + " (" + error + ")"); }
}
