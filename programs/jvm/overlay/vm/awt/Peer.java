package vm.awt;

import java.awt.*;
import java.awt.event.PaintEvent;
import java.awt.image.*;
import java.awt.peer.*;
import sun.awt.AWTAccessor;
import sun.awt.CausedFocusEvent;
import sun.java2d.pipe.Region;

/** A component on the screen: it has a place, and nothing is painted. Windows are never larger than the screen. */
class Peer implements CanvasPeer {
    final Component target;
    Peer(Component target) { this.target = target; ScreenToolkit.Count.made(target, this); }

    static class Holder extends Peer implements PanelPeer {
        Holder(Component target) { super(target); }
        @Override public Insets getInsets() { return new Insets(0, 0, 0, 0); }
        @Override public void beginValidate() {}
        @Override public void endValidate() {}
        @Override public void beginLayout() {}
        @Override public void endLayout() {}
    }
    static final class Outer extends Holder implements FramePeer {
        private int state;
        Outer(Window target) { super(target); setBounds(target.getX(), target.getY(), target.getWidth(), target.getHeight(), SET_BOUNDS); }
        @Override public void setBounds(int x, int y, int width, int height, int what) {
            AWTAccessor.ComponentAccessor a = AWTAccessor.getComponentAccessor();
            a.setSize(target, Math.min(width, Screen.WIDTH), Math.min(height, Screen.HEIGHT));
            a.setLocation(target, Math.max(0, Math.min(x, Screen.WIDTH - target.getWidth())), Math.max(0, Math.min(y, Screen.HEIGHT - target.getHeight())));
        }
        @Override public void toFront() {}
        @Override public void toBack() {}
        @Override public void updateAlwaysOnTopState() {}
        @Override public void updateFocusableWindowState() {}
        @Override public void setModalBlocked(Dialog d, boolean on) {}
        @Override public void updateMinimumSize() {}
        @Override public void updateIconImages() {}
        @Override public void setOpacity(float v) {}
        @Override public void setOpaque(boolean on) {}
        @Override public void updateWindow() {}
        @Override public void repositionSecurityWarning() {}
        @Override public void setTitle(String s) {}
        @Override public void setMenuBar(MenuBar m) {}
        @Override public void setResizable(boolean on) {}
        @Override public void setState(int s) { state = s; }
        @Override public int getState() { return state; }
        @Override public void setMaximizedBounds(Rectangle r) {}
        @Override public void setBoundsPrivate(int x, int y, int width, int height) { setBounds(x, y, width, height, SET_BOUNDS); }
        @Override public Rectangle getBoundsPrivate() { return target.getBounds(); }
        @Override public void emulateActivation(boolean on) {}
    }
    /** Holds a text that nobody sees. */
    static final class Text extends Peer implements TextAreaPeer {
        private String text;
        private int from, to;
        Text(TextArea target) { super(target); text = target.getText(); }
        @Override public void insert(String s, int at) { replaceRange(s, at, at); }
        @Override public void replaceRange(String s, int start, int end) { text = text.substring(0, start) + s + text.substring(end); }
        @Override public Dimension getPreferredSize(int rows, int columns) { return new Dimension(columns * 8, rows * 12); }
        @Override public Dimension getMinimumSize(int rows, int columns) { return getPreferredSize(rows, columns); }
        @Override public void setEditable(boolean on) {}
        @Override public String getText() { return text; }
        @Override public void setText(String s) { text = s == null ? "" : s; from = to = 0; }
        @Override public int getSelectionStart() { return from; }
        @Override public int getSelectionEnd() { return to; }
        @Override public void select(int start, int end) { from = start; to = end; }
        @Override public void setCaretPosition(int at) { from = to = at; }
        @Override public int getCaretPosition() { return to; }
        @Override public java.awt.im.InputMethodRequests getInputMethodRequests() { return null; }
    }

    @Override public GraphicsConfiguration getAppropriateGraphicsConfiguration(GraphicsConfiguration c) { return c; }
    @Override public GraphicsConfiguration getGraphicsConfiguration() { return Screen.here; }
    @Override public boolean updateGraphicsData(GraphicsConfiguration c) { return false; }
    @Override public ColorModel getColorModel() { return Screen.here.getColorModel(); }
    @Override public boolean isObscured() { return false; }
    @Override public boolean canDetermineObscurity() { return false; }
    @Override public void setVisible(boolean on) {}
    @Override public void setEnabled(boolean on) {}
    @Override public void paint(Graphics g) {}
    @Override public void print(Graphics g) {}
    @Override public void setBounds(int x, int y, int width, int height, int what) {}
    @Override public void handleEvent(AWTEvent e) {}
    @Override public void coalescePaintEvent(PaintEvent e) {}
    @Override public Point getLocationOnScreen() {
        Point p = new Point();
        for (Component c = target; c != null; c = c instanceof Window ? null : c.getParent()) p.translate(c.getX(), c.getY());
        return p;
    }
    @Override public Dimension getPreferredSize() { return getMinimumSize(); }
    @Override public Dimension getMinimumSize() { return target.getSize(); }
    @Override public Graphics getGraphics() { return null; }                // the picture belongs to OpenGL
    @Override public FontMetrics getFontMetrics(Font f) { return Toolkit.getDefaultToolkit().getFontMetrics(f); }
    @Override public void dispose() { ScreenToolkit.Count.gone(target, this); }
    @Override public void setForeground(Color c) {}
    @Override public void setBackground(Color c) {}
    @Override public void setFont(Font f) {}
    @Override public void updateCursorImmediately() {}
    @Override public boolean requestFocus(Component c, boolean temporary, boolean otherWindow, long time, CausedFocusEvent.Cause cause) { return false; }
    @Override public boolean isFocusable() { return true; }
    @Override public Image createImage(ImageProducer p) { return Toolkit.getDefaultToolkit().createImage(p); }
    @Override public Image createImage(int width, int height) { return new BufferedImage(width, height, BufferedImage.TYPE_INT_RGB); }
    @Override public VolatileImage createVolatileImage(int width, int height) { return null; }
    @Override public boolean prepareImage(Image i, int width, int height, ImageObserver o) { return Toolkit.getDefaultToolkit().prepareImage(i, width, height, o); }
    @Override public int checkImage(Image i, int width, int height, ImageObserver o) { return Toolkit.getDefaultToolkit().checkImage(i, width, height, o); }
    @Override public boolean handlesWheelScrolling() { return false; }
    @Override public void createBuffers(int n, BufferCapabilities c) throws AWTException { throw new AWTException("no buffers"); }
    @Override public Image getBackBuffer() { return null; }
    @Override public void flip(int x1, int y1, int x2, int y2, BufferCapabilities.FlipContents c) {}
    @Override public void destroyBuffers() {}
    @Override public void reparent(ContainerPeer p) {}
    @Override public boolean isReparentSupported() { return false; }
    @Override public void layout() {}
    @Override public void applyShape(Region r) {}
    @Override public void setZOrder(ComponentPeer above) {}
}
