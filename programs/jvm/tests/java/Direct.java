// settings: -Xmx16m
// reference: -Xmx64m -XX:MaxDirectMemorySize=256m
import java.nio.*;
import java.util.*;

/** Direct buffers may take much more than the heap: what is not touched costs nothing. */
public class Direct {
    public static void main(String[] args) {
        List<ByteBuffer> all = new ArrayList<>();
        for (int i = 0; i < 32; ++i) all.add(ByteBuffer.allocateDirect(5 << 20));
        for (int i = 0; i < 32; ++i) all.get(i).putInt((5 << 20) - 4, i * 7).put(0, (byte) i);
        long sum = 0;
        for (ByteBuffer b : all) sum = sum * 31 + b.getInt((5 << 20) - 4) + b.get(0) + b.get(1 << 20);
        System.out.println(sum);
        try {
            for (int i = 0; i < 28; ++i) all.add(ByteBuffer.allocateDirect(5 << 20));
            System.out.println("no limit");
        } catch (OutOfMemoryError e) { System.out.println("a limit: " + (all.size() > 40)); }
        all.clear();
        System.gc();
        System.out.println(ByteBuffer.allocateDirect(5 << 20).capacity());
    }
}
