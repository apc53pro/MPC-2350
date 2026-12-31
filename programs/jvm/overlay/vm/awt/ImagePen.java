package vm.awt;

import java.awt.*;
import java.awt.font.*;
import java.awt.geom.*;
import java.awt.image.*;
import java.awt.image.renderable.RenderableImage;
import java.text.AttributedCharacterIterator;
import java.util.Map;

/** Draws on a BufferedImage: images, rectangles, lines, and text in the console's font. No turning, no other shapes. */
final class ImagePen extends Graphics2D {
    private final BufferedImage to;
    private int dx, dy;                             // where 0, 0 is
    private Rectangle clip;                         // on the image; null: all of it
    private Color color = Color.WHITE, back = Color.BLACK;
    private Font font = new Font("Dialog", Font.PLAIN, 12);
    private AlphaComposite how = AlphaComposite.SrcOver;

    ImagePen(BufferedImage to) { this.to = to; }

    /** The 16 rows of a letter, 8 to 15 in the low word; the left pixel is each row's highest bit. */
    static native long letter(char c, boolean low);

    private static RuntimeException missing(String what) { return new UnsupportedOperationException("vm.awt.ImagePen." + what); }
    private Rectangle bounds() { Rectangle all = new Rectangle(0, 0, to.getWidth(), to.getHeight()); return clip == null ? all : all.intersection(clip); }

    // ---- pixels, as Java's own loops for ARGB work them out ----

    private static int mul(int a, int b) { return (a * b + 127) / 255; }
    private static int div(int a, int by) { return by == 0 ? 0 : Math.min(255, (a * 255 + by / 2) / by); }
    private int mix(int old, int now) {
        int a = now >>> 24, extra = (int) (how.getAlpha() * 255 + 0.5f), rule = how.getRule();
        if (extra != 255) a = mul(extra, a);
        if (rule == AlphaComposite.CLEAR) return 0;
        if (rule == AlphaComposite.SRC || a == 255) return a << 24 | now & 0xffffff;
        if (rule != AlphaComposite.SRC_OVER) throw missing("setComposite(rule " + rule + ")");
        if (a == 0) return old;
        int keep = mul(255 - a, old >>> 24), all = a + keep, p = all << 24;
        for (int s = 0; s < 24; s += 8) {
            int c = mul(a, now >> s & 255) + mul(keep, old >> s & 255);
            p |= (all < 255 ? div(c, all) : c) << s;
        }
        return p;
    }
    private void row(int x, int y, int n, int[] now, int from) {    // inside the clip
        int[] old = to.getRGB(x, y, n, 1, null, 0, n);
        for (int i = 0; i < n; i++) old[i] = mix(old[i], now[from + i]);
        to.setRGB(x, y, n, 1, old, 0, n);
    }
    private void fill(int x, int y, int w, int h, int argb) {
        Rectangle r = bounds().intersection(new Rectangle(x + dx, y + dy, Math.max(w, 0), Math.max(h, 0)));
        if (r.isEmpty()) return;
        int[] now = new int[r.width];
        java.util.Arrays.fill(now, argb);
        for (int i = 0; i < r.height; i++) row(r.x, r.y + i, r.width, now, 0);
    }

    // ---- images ----

    private static BufferedImage plain(Image i) {
        if (i instanceof BufferedImage) return (BufferedImage) i;
        throw missing("drawImage(" + i.getClass().getName() + ")");
    }
    private boolean copy(Image image, int dx1, int dy1, int dx2, int dy2, int sx1, int sy1, int sx2, int sy2, Color under) {
        if (image == null) return true;
        BufferedImage from = plain(image);
        boolean left = dx1 > dx2 != sx1 > sx2, up = dy1 > dy2 != sy1 > sy2;
        int x = Math.min(dx1, dx2) + dx, y = Math.min(dy1, dy2) + dy, w = Math.abs(dx2 - dx1), h = Math.abs(dy2 - dy1);
        int fx = Math.min(sx1, sx2), fy = Math.min(sy1, sy2), fw = Math.abs(sx2 - sx1), fh = Math.abs(sy2 - sy1);
        Rectangle r = bounds().intersection(new Rectangle(x, y, w, h));
        if (r.isEmpty() || fw == 0 || fh == 0) return true;
        if (from == to) { BufferedImage c = new BufferedImage(from.getWidth(), from.getHeight(), BufferedImage.TYPE_INT_ARGB); c.setRGB(0, 0, from.getWidth(), from.getHeight(), from.getRGB(0, 0, from.getWidth(), from.getHeight(), null, 0, from.getWidth()), 0, from.getWidth()); from = c; }
        int[] now = new int[r.width], line = null;
        for (int i = 0, last = -1; i < r.height; i++) {
            int v = (int) ((2L * (r.y + i - y) + 1) * fh / (2L * h)), sy = fy + (up ? fh - 1 - v : v);
            if (sy < 0 || sy >= from.getHeight()) continue;
            if (sy != last) { line = from.getRGB(0, sy, from.getWidth(), 1, line, 0, from.getWidth()); last = sy; }
            int a = -1, b = -1;                     // the part of the row that has a source
            for (int k = 0; k < r.width; k++) {
                int u = (int) ((2L * (r.x + k - x) + 1) * fw / (2L * w)), sx = fx + (left ? fw - 1 - u : u);
                if (sx < 0 || sx >= line.length) continue;
                if (a < 0) a = k;
                b = k;
                now[k] = under == null ? line[sx] : over(under.getRGB(), line[sx]);
            }
            if (a >= 0) row(r.x + a, r.y + i, b - a + 1, now, a);
        }
        return true;
    }
    private static int over(int under, int p) {
        int a = p >>> 24, out = 0xff000000;
        for (int s = 0; s < 24; s += 8) out |= mul(a, p >> s & 255) + mul(255 - a, under >> s & 255) << s;
        return out;
    }
    @Override public boolean drawImage(Image i, int x, int y, ImageObserver o) { return i == null || drawImage(i, x, y, plain(i).getWidth(), plain(i).getHeight(), null, o); }
    @Override public boolean drawImage(Image i, int x, int y, int w, int h, ImageObserver o) { return drawImage(i, x, y, w, h, null, o); }
    @Override public boolean drawImage(Image i, int x, int y, Color under, ImageObserver o) { return i == null || drawImage(i, x, y, plain(i).getWidth(), plain(i).getHeight(), under, o); }
    @Override public boolean drawImage(Image i, int x, int y, int w, int h, Color under, ImageObserver o) { return i == null || w <= 0 || h <= 0 || copy(i, x, y, x + w, y + h, 0, 0, plain(i).getWidth(), plain(i).getHeight(), under); }
    @Override public boolean drawImage(Image i, int dx1, int dy1, int dx2, int dy2, int sx1, int sy1, int sx2, int sy2, ImageObserver o) { return copy(i, dx1, dy1, dx2, dy2, sx1, sy1, sx2, sy2, null); }
    @Override public boolean drawImage(Image i, int dx1, int dy1, int dx2, int dy2, int sx1, int sy1, int sx2, int sy2, Color under, ImageObserver o) { return copy(i, dx1, dy1, dx2, dy2, sx1, sy1, sx2, sy2, under); }
    @Override public void drawImage(BufferedImage i, BufferedImageOp op, int x, int y) { drawImage(op == null ? i : op.filter(i, null), x, y, null); }
    @Override public boolean drawImage(Image i, AffineTransform t, ImageObserver o) {
        if (t.getShearX() != 0 || t.getShearY() != 0) throw missing("drawImage with a turning transform");
        int w = plain(i).getWidth(), h = plain(i).getHeight(), x = (int) Math.round(t.getTranslateX()), y = (int) Math.round(t.getTranslateY());
        return copy(i, x, y, x + (int) Math.round(w * t.getScaleX()), y + (int) Math.round(h * t.getScaleY()), 0, 0, w, h, null);
    }

    // ---- rectangles, lines, text ----

    @Override public void fillRect(int x, int y, int w, int h) { fill(x, y, w, h, color.getRGB()); }
    @Override public void clearRect(int x, int y, int w, int h) { AlphaComposite was = how; how = AlphaComposite.Src; fill(x, y, w, h, back.getRGB()); how = was; }
    @Override public void drawRect(int x, int y, int w, int h) {
        if (w < 0 || h < 0) return;
        if (w == 0 || h == 0) { fill(x, y, w + 1, h + 1, color.getRGB()); return; }
        int c = color.getRGB();
        fill(x, y, w, 1, c); fill(x + w, y, 1, h, c); fill(x + 1, y + h, w, 1, c); fill(x, y + 1, 1, h, c);
    }
    @Override public void drawLine(int x1, int y1, int x2, int y2) {
        int w = Math.abs(x2 - x1), h = Math.abs(y2 - y1), sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1, c = color.getRGB();
        if (h == 0) { fill(Math.min(x1, x2), y1, w + 1, 1, c); return; }
        if (w == 0) { fill(x1, Math.min(y1, y2), 1, h + 1, c); return; }
        for (int e = w - h; ; ) {
            fill(x1, y1, 1, 1, c);
            if (x1 == x2 && y1 == y2) return;
            int d = 2 * e;
            if (d > -h) { e -= h; x1 += sx; }
            if (d < w) { e += w; y1 += sy; }
        }
    }
    @Override public void drawPolyline(int[] x, int[] y, int n) { for (int i = 1; i < n; i++) drawLine(x[i - 1], y[i - 1], x[i], y[i]); }
    @Override public void drawPolygon(int[] x, int[] y, int n) { drawPolyline(x, y, n); if (n > 1) drawLine(x[n - 1], y[n - 1], x[0], y[0]); }
    @Override public void drawString(String s, int x, int y) {      // y: the line under the letters
        int c = color.getRGB();
        for (int i = 0; i < s.length(); i++) for (int part = 0; part < 2; part++) {
            long rows = letter(s.charAt(i), part == 1);
            for (int b = 0; b < 64; b++) if (rows << b < 0) fill(x + 8 * i + b % 8, y - 13 + 8 * part + b / 8, 1, 1, c);
        }
    }
    @Override public void drawString(String s, float x, float y) { drawString(s, Math.round(x), Math.round(y)); }
    @Override public void copyArea(int x, int y, int w, int h, int by, int down) { AlphaComposite was = how; how = AlphaComposite.Src; copy(to, x + by, y + down, x + by + w, y + down + h, x + dx, y + dy, x + dx + w, y + dy + h, null); how = was; }
    @Override public void fill(Shape s) {
        if (!(s instanceof Rectangle2D)) throw missing("fill(" + s.getClass().getName() + ")");
        Rectangle2D r = (Rectangle2D) s;
        int x = (int) Math.ceil(r.getMinX() - 0.5), y = (int) Math.ceil(r.getMinY() - 0.5);
        fillRect(x, y, (int) Math.ceil(r.getMaxX() - 0.5) - x, (int) Math.ceil(r.getMaxY() - 0.5) - y);
    }

    // ---- state ----

    @Override public Graphics create() { ImagePen p = new ImagePen(to); p.dx = dx; p.dy = dy; p.clip = clip; p.color = color; p.back = back; p.font = font; p.how = how; return p; }
    @Override public void dispose() {}
    @Override public void translate(int x, int y) { dx += x; dy += y; }
    @Override public void translate(double x, double y) { translate((int) Math.round(x), (int) Math.round(y)); }
    @Override public Color getColor() { return color; }
    @Override public void setColor(Color c) { if (c != null) color = c; }
    @Override public Paint getPaint() { return color; }
    @Override public void setPaint(Paint p) { if (p instanceof Color) color = (Color) p; else if (p != null) throw missing("setPaint(" + p.getClass().getName() + ")"); }
    @Override public Color getBackground() { return back; }
    @Override public void setBackground(Color c) { back = c; }
    @Override public Composite getComposite() { return how; }
    @Override public void setComposite(Composite c) { if (!(c instanceof AlphaComposite)) throw missing("setComposite(" + c + ")"); how = (AlphaComposite) c; }
    @Override public void setPaintMode() { how = AlphaComposite.SrcOver; }
    @Override public void setXORMode(Color c) { throw missing("setXORMode"); }
    @Override public Font getFont() { return font; }
    @Override public void setFont(Font f) { if (f != null) font = f; }
    @Override public FontMetrics getFontMetrics(Font f) { return metrics(f); }
    static FontMetrics metrics(Font f) {
        return new FontMetrics(f) {
            @Override public int getAscent() { return 13; }
            @Override public int getDescent() { return 3; }
            @Override public int charWidth(char c) { return 8; }
            @Override public int charWidth(int c) { return 8; }
            @Override public int stringWidth(String s) { return 8 * s.length(); }
            @Override public int charsWidth(char[] c, int from, int n) { return 8 * n; }
        };
    }
    @Override public Rectangle getClipBounds() { return clip == null ? null : new Rectangle(clip.x - dx, clip.y - dy, clip.width, clip.height); }
    @Override public Shape getClip() { return getClipBounds(); }
    @Override public void setClip(int x, int y, int w, int h) { clip = new Rectangle(x + dx, y + dy, Math.max(w, 0), Math.max(h, 0)); }
    @Override public void setClip(Shape s) { if (s == null) clip = null; else if (s instanceof Rectangle2D) { Rectangle r = s.getBounds(); setClip(r.x, r.y, r.width, r.height); } else throw missing("setClip(" + s.getClass().getName() + ")"); }
    @Override public void clipRect(int x, int y, int w, int h) { Rectangle was = clip; setClip(x, y, w, h); if (was != null) { clip = clip.intersection(was); if (clip.isEmpty()) clip = new Rectangle(); } }
    @Override public void clip(Shape s) { if (!(s instanceof Rectangle2D)) throw missing("clip"); Rectangle r = s.getBounds(); clipRect(r.x, r.y, r.width, r.height); }
    @Override public AffineTransform getTransform() { return AffineTransform.getTranslateInstance(dx, dy); }
    @Override public void setTransform(AffineTransform t) { dx = dy = 0; transform(t); }
    @Override public void transform(AffineTransform t) { if ((t.getType() & ~AffineTransform.TYPE_TRANSLATION) != 0) throw missing("transform"); translate(t.getTranslateX(), t.getTranslateY()); }
    @Override public void scale(double x, double y) { if (x != 1 || y != 1) throw missing("scale"); }
    @Override public void rotate(double a) { if (a != 0) throw missing("rotate"); }
    @Override public void rotate(double a, double x, double y) { rotate(a); }
    @Override public void shear(double x, double y) { if (x != 0 || y != 0) throw missing("shear"); }
    private final RenderingHints hints = new RenderingHints(null);          // kept, without effect
    @Override public Object getRenderingHint(RenderingHints.Key k) { return hints.get(k); }
    @Override public void setRenderingHint(RenderingHints.Key k, Object v) { hints.put(k, v); }
    @Override public RenderingHints getRenderingHints() { return (RenderingHints) hints.clone(); }
    @Override public void setRenderingHints(Map<?, ?> m) { hints.clear(); hints.putAll(m); }
    @Override public void addRenderingHints(Map<?, ?> m) { hints.putAll(m); }
    private Stroke stroke = new BasicStroke();
    @Override public Stroke getStroke() { return stroke; }
    @Override public void setStroke(Stroke s) { stroke = s; }
    @Override public GraphicsConfiguration getDeviceConfiguration() { return null; }

    // ---- not here ----

    @Override public FontRenderContext getFontRenderContext() { throw missing("getFontRenderContext"); }
    @Override public boolean hit(Rectangle r, Shape s, boolean on) { throw missing("hit"); }
    @Override public void draw(Shape s) { if (!(s instanceof Rectangle)) throw missing("draw(" + s.getClass().getName() + ")"); Rectangle r = (Rectangle) s; drawRect(r.x, r.y, r.width, r.height); }
    @Override public void drawString(AttributedCharacterIterator i, int x, int y) { throw missing("drawString(AttributedCharacterIterator)"); }
    @Override public void drawString(AttributedCharacterIterator i, float x, float y) { throw missing("drawString(AttributedCharacterIterator)"); }
    @Override public void drawGlyphVector(GlyphVector g, float x, float y) { throw missing("drawGlyphVector"); }
    @Override public void drawRenderedImage(RenderedImage i, AffineTransform t) { throw missing("drawRenderedImage"); }
    @Override public void drawRenderableImage(RenderableImage i, AffineTransform t) { throw missing("drawRenderableImage"); }
    @Override public void drawRoundRect(int x, int y, int w, int h, int a, int b) { throw missing("drawRoundRect"); }
    @Override public void fillRoundRect(int x, int y, int w, int h, int a, int b) { throw missing("fillRoundRect"); }
    @Override public void drawOval(int x, int y, int w, int h) { throw missing("drawOval"); }
    @Override public void fillOval(int x, int y, int w, int h) { throw missing("fillOval"); }
    @Override public void drawArc(int x, int y, int w, int h, int a, int b) { throw missing("drawArc"); }
    @Override public void fillArc(int x, int y, int w, int h, int a, int b) { throw missing("fillArc"); }
    @Override public void fillPolygon(int[] x, int[] y, int n) { throw missing("fillPolygon"); }
}
