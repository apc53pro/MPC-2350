package org.lwjgl.input;

import org.lwjgl.LWJGLException;

public class Keyboard {
    public static final char CHAR_NONE = 0;
    public static final int KEYBOARD_SIZE = 256;
    public static final int
        KEY_NONE = 0, KEY_ESCAPE = 1, KEY_1 = 2, KEY_2 = 3, KEY_3 = 4, KEY_4 = 5, KEY_5 = 6, KEY_6 = 7, KEY_7 = 8, KEY_8 = 9, KEY_9 = 10, KEY_0 = 11,
        KEY_MINUS = 12, KEY_EQUALS = 13, KEY_BACK = 14, KEY_TAB = 15, KEY_Q = 16, KEY_W = 17, KEY_E = 18, KEY_R = 19, KEY_T = 20, KEY_Y = 21,
        KEY_U = 22, KEY_I = 23, KEY_O = 24, KEY_P = 25, KEY_LBRACKET = 26, KEY_RBRACKET = 27, KEY_RETURN = 28, KEY_LCONTROL = 29, KEY_A = 30,
        KEY_S = 31, KEY_D = 32, KEY_F = 33, KEY_G = 34, KEY_H = 35, KEY_J = 36, KEY_K = 37, KEY_L = 38, KEY_SEMICOLON = 39, KEY_APOSTROPHE = 40,
        KEY_GRAVE = 41, KEY_LSHIFT = 42, KEY_BACKSLASH = 43, KEY_Z = 44, KEY_X = 45, KEY_C = 46, KEY_V = 47, KEY_B = 48, KEY_N = 49, KEY_M = 50,
        KEY_COMMA = 51, KEY_PERIOD = 52, KEY_SLASH = 53, KEY_RSHIFT = 54, KEY_MULTIPLY = 55, KEY_LMENU = 56, KEY_SPACE = 57, KEY_CAPITAL = 58,
        KEY_F1 = 59, KEY_F2 = 60, KEY_F3 = 61, KEY_F4 = 62, KEY_F5 = 63, KEY_F6 = 64, KEY_F7 = 65, KEY_F8 = 66, KEY_F9 = 67, KEY_F10 = 68,
        KEY_NUMLOCK = 69, KEY_SCROLL = 70, KEY_NUMPAD7 = 71, KEY_NUMPAD8 = 72, KEY_NUMPAD9 = 73, KEY_SUBTRACT = 74, KEY_NUMPAD4 = 75,
        KEY_NUMPAD5 = 76, KEY_NUMPAD6 = 77, KEY_ADD = 78, KEY_NUMPAD1 = 79, KEY_NUMPAD2 = 80, KEY_NUMPAD3 = 81, KEY_NUMPAD0 = 82, KEY_DECIMAL = 83,
        KEY_F11 = 87, KEY_F12 = 88, KEY_F13 = 100, KEY_F14 = 101, KEY_F15 = 102, KEY_NUMPADENTER = 156, KEY_RCONTROL = 157, KEY_NUMPADCOMMA = 179,
        KEY_DIVIDE = 181, KEY_SYSRQ = 183, KEY_RMENU = 184, KEY_PAUSE = 197, KEY_HOME = 199, KEY_UP = 200, KEY_PRIOR = 201, KEY_LEFT = 203,
        KEY_RIGHT = 205, KEY_END = 207, KEY_DOWN = 208, KEY_NEXT = 209, KEY_INSERT = 210, KEY_DELETE = 211, KEY_LMETA = 219, KEY_RMETA = 220,
        KEY_APPS = 221, KEY_POWER = 222, KEY_SLEEP = 223;
    private static boolean created, repeat;
    private static int key, character;
    private static boolean pressed, again;
    private Keyboard() {}
    private static native int event();              // the key, whether it is down << 8, whether it was before << 9, the character << 16; -1: none
    private static native void repeats(boolean on);
    public static void create() throws LWJGLException { created = true; }
    public static void destroy() { created = false; }
    public static boolean isCreated() { return created; }
    public static void poll() {}
    public static boolean next() {
        int e = event();
        if (e == -1) return false;
        key = e & 255;
        pressed = (e & 256) != 0;
        again = (e & 512) != 0;
        character = e >>> 16;
        return true;
    }
    public static native boolean isKeyDown(int key);
    public static native String getKeyName(int key);
    public static native int getKeyIndex(String name);
    public static int getKeyCount() { return 256; }
    public static void enableRepeatEvents(boolean on) { repeat = on; repeats(on); }
    public static boolean areRepeatEventsEnabled() { return repeat; }
    public static boolean isRepeatEvent() { return again; }
    public static char getEventCharacter() { return (char) character; }
    public static int getEventKey() { return key; }
    public static boolean getEventKeyState() { return pressed; }
    public static long getEventNanoseconds() { return System.nanoTime(); }
}
