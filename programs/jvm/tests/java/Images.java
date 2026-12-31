import java.awt.*;
import java.awt.image.BufferedImage;
import java.util.zip.CRC32;
/** Drawing on images: rectangles, lines and other images, with every mixture of see-through and solid. */
public class Images {
    static BufferedImage at = new BufferedImage(40, 30, BufferedImage.TYPE_INT_ARGB);
    static void told(String what) {
        CRC32 c = new CRC32();
        int[] all = at.getRGB(0, 0, at.getWidth(), at.getHeight(), null, 0, at.getWidth());
        for (int p : all) { c.update(p); c.update(p >> 8); c.update(p >> 16); c.update(p >>> 24); }
        System.out.println(what + " " + Long.toHexString(c.getValue()) + " " + Integer.toHexString(at.getRGB(6, 7)));
    }
    static BufferedImage tile(int type) {
        BufferedImage b = new BufferedImage(8, 6, type);
        for (int y = 0; y < 6; y++) for (int x = 0; x < 8; x++) b.setRGB(x, y, (x * 36) << 24 | x * 30 << 16 | y * 50 << 8 | 200 - x * y);
        return b;
    }
    public static void main(String[] args) {
        Graphics2D g = at.createGraphics();
        BufferedImage t = tile(BufferedImage.TYPE_INT_ARGB), solid = tile(BufferedImage.TYPE_INT_RGB);
        g.setColor(new Color(10, 200, 30)); g.fillRect(2, 3, 20, 15); told("fill");
        g.setColor(new Color(250, 20, 130, 128)); g.fillRect(10, 8, 50, 50); told("half");
        g.fillRect(-5, -5, 8, 9); g.fillRect(3, 3, 0, 5); g.fillRect(3, 3, -2, 5); told("edge");
        g.drawImage(t, 3, 5, null); told("image");
        g.drawImage(t, 36, -2, null); g.drawImage(t, -4, 27, null); told("outside");
        g.drawImage(solid, 20, 20, null); told("solid");
        g.setColor(new Color(90, 60, 200)); g.fillRect(0, 0, 40, 30);          // onto see-through pixels Java mixes scaled ones a little differently, by 1 of 255
        g.drawImage(t, 1, 14, 16, 12, null); told("large");
        g.drawImage(t, 20, 1, 4, 3, null); told("small");
        g.drawImage(t, 0, 0, 8, 6, 8, 0, 0, 6, null); told("turned");
        g.drawImage(t, 30, 10, 38, 16, 0, 6, 8, 0, null); told("upside down");
        g.drawImage(t, 12, 2, Color.BLUE, null); told("on blue");
        g.setClip(5, 5, 10, 10); g.setColor(Color.RED); g.fillRect(0, 0, 40, 30); told("clip"); System.out.println(g.getClipBounds());
        g.clipRect(8, 0, 40, 9); g.setColor(Color.YELLOW); g.fillRect(0, 0, 40, 30); told("smaller clip"); System.out.println(g.getClipBounds());
        g.setClip(null);
        g.setComposite(AlphaComposite.Src); g.drawImage(t, 25, 22, null); told("replaced");
        g.setComposite(AlphaComposite.getInstance(AlphaComposite.SRC_OVER, 0.5f)); g.drawImage(solid, 28, 2, null); told("faint");
        g.setComposite(AlphaComposite.SrcOver);
        g.setColor(Color.WHITE); g.drawRect(1, 1, 37, 27); g.drawLine(3, 20, 12, 20); g.drawLine(12, 25, 12, 4); told("lines");
        g.translate(4, 2); g.fillRect(0, 0, 3, 3); g.clearRect(5, 5, 4, 4); told("moved");
        Graphics2D other = (Graphics2D) g.create(); other.translate(9, 9); other.fillRect(0, 0, 2, 2); told("copy"); g.fillRect(6, 0, 1, 1); told("first again"); g.dispose();
        BufferedImage text = new BufferedImage(100, 30, BufferedImage.TYPE_INT_ARGB);
        g = text.createGraphics(); g.setColor(Color.BLACK); g.drawString("missing", 5, 20); g.dispose();
        int seen = 0; for (int p : text.getRGB(0, 0, 100, 30, null, 0, 100)) if (p != 0) seen++;
        System.out.println(seen > 20);
        at = new BufferedImage(16, 16, BufferedImage.TYPE_INT_RGB); g = at.createGraphics(); g.drawImage(t, 0, 0, null); g.drawImage(t, 6, 6, null); told("on solid");
        at = new BufferedImage(16, 16, BufferedImage.TYPE_4BYTE_ABGR); g = at.createGraphics(); g.drawImage(t, 0, 0, null); g.drawImage(t, 2, 1, null); told("on bytes");
    }
}
