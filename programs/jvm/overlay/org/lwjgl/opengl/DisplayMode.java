package org.lwjgl.opengl;

public final class DisplayMode {
    private final int width, height, bits, frequency;
    public DisplayMode(int width, int height) { this(width, height, 0, 0); }
    DisplayMode(int width, int height, int bits, int frequency) { this.width = width; this.height = height; this.bits = bits; this.frequency = frequency; }
    public boolean isFullscreenCapable() { return bits != 0; }
    public int getWidth() { return width; }
    public int getHeight() { return height; }
    public int getBitsPerPixel() { return bits; }
    public int getFrequency() { return frequency; }
    @Override public boolean equals(Object o) { return o instanceof DisplayMode && ((DisplayMode) o).width == width && ((DisplayMode) o).height == height && ((DisplayMode) o).bits == bits && ((DisplayMode) o).frequency == frequency; }
    @Override public int hashCode() { return width ^ height ^ frequency ^ bits; }
    @Override public String toString() { return width + " x " + height + " x " + bits + " @" + frequency + "Hz"; }
}
