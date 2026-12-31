package org.lwjgl;

public final class Sys {
    private Sys() {}
    public static String getVersion() { return "2.4.2"; }
    public static void initialize() {}
    public static boolean is64Bit() { return false; }
    public static long getTimerResolution() { return 1000; }
    public static long getTime() { return System.nanoTime() / 1000000; }
    public static void alert(String title, String message) { System.err.println(title + ": " + message); }
    public static boolean openURL(String url) { return false; }     // there is no browser
    public static String getClipboard() { return null; }
}
