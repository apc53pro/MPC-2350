package org.lwjgl.opengl;

import java.awt.Canvas;
import java.nio.ByteBuffer;
import org.lwjgl.LWJGLException;
import org.lwjgl.input.Keyboard;
import org.lwjgl.input.Mouse;

/** The one window is the screen. A larger one is shown smaller. */
public final class Display {
    private static final DisplayMode screen = new DisplayMode(640, 480, 16, 60);
    private static DisplayMode mode = screen;
    private static boolean created, fullscreen, told;
    private static String title = "Game";
    private static Canvas parent;
    private static long next;                       // for sync()
    private Display() {}

    private static native boolean open(int width, int height);
    private static native void close();
    private static native void window(int width, int height);
    private static native void show();
    private static native void poll();
    private static native boolean closing();
    private static native boolean dirty();
    static void check() { if (!created) throw new IllegalStateException("Display not created"); }

    public static DisplayMode[] getAvailableDisplayModes() throws LWJGLException { return new DisplayMode[] {screen}; }
    public static DisplayMode getDesktopDisplayMode() { return screen; }
    public static DisplayMode getDisplayMode() { return mode; }
    public static void setDisplayMode(DisplayMode m) throws LWJGLException {
        if (m == null) throw new NullPointerException("mode must be non-null");
        mode = m;
        if (created) window(getWidth(), getHeight());
    }
    public static void setDisplayModeAndFullscreen(DisplayMode m) throws LWJGLException { setDisplayMode(m); fullscreen = m.isFullscreenCapable(); }
    public static void create() throws LWJGLException { create(new PixelFormat()); }
    public static void create(PixelFormat format) throws LWJGLException {
        if (created) throw new IllegalStateException("Only one LWJGL context may be instantiated at any one time.");
        if (!open(getWidth(), getHeight())) throw new LWJGLException("There is no screen to draw on");
        created = true;
        Keyboard.create();
        Mouse.create();
    }
    public static void destroy() { created = false; close(); }
    public static boolean isCreated() { return created; }
    public static boolean isCurrent() { return created; }
    public static void makeCurrent() {}
    public static void releaseContext() {}
    public static void swapBuffers() { check(); show(); }
    public static void update() { update(true); }
    public static void update(boolean messages) { check(); show(); if (messages) processMessages(); }
    public static void processMessages() {
        check();
        poll();
        if (!closing() || told || parent == null) return;
        told = true;                                // the frame around the canvas hears of it too
        java.awt.Component w = parent;
        while (w != null && !(w instanceof java.awt.Window)) w = w.getParent();
        if (w != null) java.awt.Toolkit.getDefaultToolkit().getSystemEventQueue().postEvent(new java.awt.event.WindowEvent((java.awt.Window) w, java.awt.event.WindowEvent.WINDOW_CLOSING));
    }
    public static void sync(int fps) {
        if (fps <= 0) return;
        long now = System.nanoTime();
        try { if (next - now > 1000000) Thread.sleep((next - now) / 1000000); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
        next = Math.max(next, now) + 1000000000L / fps;
    }
    public static boolean isActive() { check(); return true; }
    public static boolean isVisible() { check(); return true; }
    public static boolean isDirty() { check(); return dirty(); }
    public static boolean isCloseRequested() { check(); return closing(); }
    public static boolean wasResized() { return false; }
    public static int getX() { return 0; }
    public static int getY() { return 0; }
    public static int getWidth() { return parent != null && !fullscreen ? parent.getWidth() : mode.getWidth(); }
    public static int getHeight() { return parent != null && !fullscreen ? parent.getHeight() : mode.getHeight(); }
    public static void setParent(Canvas c) throws LWJGLException {
        if (c != null && !c.isDisplayable()) throw new LWJGLException("Parent.isDisplayable() must be true");
        parent = c;
    }
    public static Canvas getParent() { return parent; }
    public static void setFullscreen(boolean on) throws LWJGLException { fullscreen = on; if (created) window(getWidth(), getHeight()); }
    public static boolean isFullscreen() { return fullscreen; }
    public static void setTitle(String t) { title = t == null ? "" : t; }
    public static String getTitle() { return title; }
    public static int setIcon(ByteBuffer[] icons) { return 0; }
    public static void setLocation(int x, int y) {}
    public static void setResizable(boolean on) {}
    public static boolean isResizable() { return false; }
    public static void setVSyncEnabled(boolean on) {}
    public static void setSwapInterval(int n) {}
    public static void setInitialBackground(float r, float g, float b) {}
    public static void setDisplayConfiguration(float gamma, float brightness, float contrast) throws LWJGLException {}
    public static String getAdapter() { return "MPC-2350"; }
    public static String getVersion() { return "1"; }
}
