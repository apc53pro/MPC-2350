package org.lwjgl.opengl;

/** What the program would like. The screen has 5, 6 and 5 bits of color and 24 of depth, whatever is asked. */
public final class PixelFormat {
    private final int bits, alpha, depth, stencil, samples;
    public PixelFormat() { this(0, 8, 0); }
    public PixelFormat(int alpha, int depth, int stencil) { this(alpha, depth, stencil, 0); }
    public PixelFormat(int alpha, int depth, int stencil, int samples) { this(0, alpha, depth, stencil, samples); }
    public PixelFormat(int bits, int alpha, int depth, int stencil, int samples) { this.bits = bits; this.alpha = alpha; this.depth = depth; this.stencil = stencil; this.samples = samples; }
    public int getBitsPerPixel() { return bits; }
    public int getAlphaBits() { return alpha; }
    public int getDepthBits() { return depth; }
    public int getStencilBits() { return stencil; }
    public int getSamples() { return samples; }
    public PixelFormat withBitsPerPixel(int n) { return new PixelFormat(n, alpha, depth, stencil, samples); }
    public PixelFormat withAlphaBits(int n) { return new PixelFormat(bits, n, depth, stencil, samples); }
    public PixelFormat withDepthBits(int n) { return new PixelFormat(bits, alpha, n, stencil, samples); }
    public PixelFormat withStencilBits(int n) { return new PixelFormat(bits, alpha, depth, n, samples); }
    public PixelFormat withSamples(int n) { return new PixelFormat(bits, alpha, depth, stencil, n); }
}
