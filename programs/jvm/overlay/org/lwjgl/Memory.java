package org.lwjgl;

import java.nio.*;

/** Not LWJGL's own: where a buffer's next element lies in the VM's memory. */
public final class Memory {
    private Memory() {}
    private static int shift(Buffer b) { return b instanceof ByteBuffer ? 0 : b instanceof ShortBuffer || b instanceof CharBuffer ? 1 : b instanceof LongBuffer || b instanceof DoubleBuffer ? 3 : 2; }
    public static int bytes(Buffer b) { return b.remaining() << shift(b); }
    public static int at(Buffer b) {
        if (!b.isDirect()) throw new IllegalArgumentException("Buffer is not direct");
        return (int) ((sun.nio.ch.DirectBuffer) b).address() + (b.position() << shift(b));
    }
    public static int at(Buffer b, int least) {
        if (b.remaining() < least) throw new IllegalArgumentException("Number of remaining buffer elements is " + b.remaining() + ", must be at least " + least);
        return at(b);
    }
}
