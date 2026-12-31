package org.lwjgl.input;

import org.lwjgl.LWJGLException;

/** Places count from the window's lower left corner. */
public class Mouse {
    private static boolean created, grabbed;
    private Mouse() {}
    private static native int value(int which);     // 0: x, 1: y, 2: way in x since the last time, 3: in y, 4: the wheel's; 8 to 13: the event's x, y, button, whether it went down, wheel; ways in x and y
    private static native void place(int x, int y);
    private static native void hold(boolean on);
    public static void create() throws LWJGLException { created = true; }
    public static void destroy() { created = false; setGrabbed(false); }
    public static boolean isCreated() { return created; }
    public static boolean isInsideWindow() { return true; }
    public static void poll() {}
    public static native boolean next();
    public static native boolean isButtonDown(int button);
    public static int getButtonCount() { return 3; }
    public static int getButtonIndex(String name) { return name.matches("BUTTON[0-2]") ? name.charAt(6) - '0' : -1; }
    public static String getButtonName(int button) { return button < 0 || button > 2 ? null : "BUTTON" + button; }
    public static boolean hasWheel() { return true; }
    public static int getX() { return value(0); }
    public static int getY() { return value(1); }
    public static int getDX() { return value(2); }
    public static int getDY() { return value(3); }
    public static int getDWheel() { return value(4); }
    public static int getEventX() { return value(8); }
    public static int getEventY() { return value(9); }
    public static int getEventButton() { return value(10); }
    public static boolean getEventButtonState() { return value(11) != 0; }
    public static int getEventDWheel() { return value(12); }
    public static int getEventDX() { return value(13); }
    public static int getEventDY() { return value(14); }
    public static long getEventNanoseconds() { return System.nanoTime(); }
    public static void setCursorPosition(int x, int y) { place(x, y); }
    public static boolean isGrabbed() { return grabbed; }
    public static void setGrabbed(boolean on) { grabbed = on; hold(on); }
    public static Cursor setNativeCursor(Cursor c) throws LWJGLException { return null; }
}
