package vm.awt;

import java.awt.*;
import java.awt.datatransfer.Clipboard;
import java.awt.dnd.*;
import java.awt.dnd.peer.DragSourceContextPeer;
import java.awt.font.TextAttribute;
import java.awt.im.InputMethodHighlight;
import java.awt.image.*;
import java.awt.peer.*;
import java.net.URL;
import java.util.*;
import sun.awt.AppContext;
import sun.awt.SunToolkit;

/** Windows, panels, canvases and text areas that have a place on the screen but no look. OpenGL draws on it; buttons and menus are missing. */
public final class ScreenToolkit extends Toolkit implements sun.awt.KeyboardFocusManagerPeerProvider {
    private final EventQueue queue = new EventQueue();
    public ScreenToolkit() { AppContext.getAppContext().put(AppContext.EVENT_QUEUE_KEY, queue); }     // there AWT looks when the last window is gone
    /** AWT counts the peers, and ends its thread without any. */
    abstract static class Count extends SunToolkit {
        static void made(Component c, Peer p) { targetCreatedPeer(c, p); }
        static void gone(Component c, Peer p) { targetDisposedPeer(c, p); }
    }
    private final Clipboard clipboard = new Clipboard("System");
    private static UnsupportedOperationException missing(String what) { return new UnsupportedOperationException("vm.awt.ScreenToolkit has no " + what); }

    @Override protected FramePeer createFrame(Frame target) { return new Peer.Outer(target); }
    @Override protected WindowPeer createWindow(Window target) { return new Peer.Outer(target); }
    @Override protected CanvasPeer createCanvas(Canvas target) { return new Peer(target); }
    @Override protected PanelPeer createPanel(Panel target) { return new Peer.Holder(target); }
    @Override protected TextAreaPeer createTextArea(TextArea target) { return new Peer.Text(target); }
    @Override protected ButtonPeer createButton(Button target) { throw missing("Button"); }
    @Override protected TextFieldPeer createTextField(TextField target) { throw missing("TextField"); }
    @Override protected LabelPeer createLabel(Label target) { throw missing("Label"); }
    @Override protected ListPeer createList(java.awt.List target) { throw missing("List"); }
    @Override protected CheckboxPeer createCheckbox(Checkbox target) { throw missing("Checkbox"); }
    @Override protected ScrollbarPeer createScrollbar(Scrollbar target) { throw missing("Scrollbar"); }
    @Override protected ScrollPanePeer createScrollPane(ScrollPane target) { throw missing("ScrollPane"); }
    @Override protected ChoicePeer createChoice(Choice target) { throw missing("Choice"); }
    @Override protected DialogPeer createDialog(Dialog target) { throw missing("Dialog"); }
    @Override protected MenuBarPeer createMenuBar(MenuBar target) { throw missing("MenuBar"); }
    @Override protected MenuPeer createMenu(Menu target) { throw missing("Menu"); }
    @Override protected PopupMenuPeer createPopupMenu(PopupMenu target) { throw missing("PopupMenu"); }
    @Override protected MenuItemPeer createMenuItem(MenuItem target) { throw missing("MenuItem"); }
    @Override protected FileDialogPeer createFileDialog(FileDialog target) { throw missing("FileDialog"); }
    @Override protected CheckboxMenuItemPeer createCheckboxMenuItem(CheckboxMenuItem target) { throw missing("CheckboxMenuItem"); }
    @Override protected DesktopPeer createDesktopPeer(Desktop target) { throw missing("Desktop"); }
    @Override public PrintJob getPrintJob(Frame frame, String title, Properties p) { return null; }
    @Override public DragSourceContextPeer createDragSourceContextPeer(DragGestureEvent e) throws InvalidDnDOperationException { throw new InvalidDnDOperationException("nothing can be dragged"); }

    @Override public Dimension getScreenSize() { return new Dimension(Screen.WIDTH, Screen.HEIGHT); }
    @Override public int getScreenResolution() { return 96; }
    @Override public ColorModel getColorModel() { return Screen.here.getColorModel(); }
    @Override public void sync() {}
    @Override public void beep() {}
    @Override public Clipboard getSystemClipboard() { return clipboard; }           // this program's own
    @Override protected EventQueue getSystemEventQueueImpl() { return queue; }
    @Override public boolean isModalityTypeSupported(Dialog.ModalityType t) { return false; }
    @Override public boolean isModalExclusionTypeSupported(Dialog.ModalExclusionType t) { return false; }
    @Override public Map<TextAttribute, ?> mapInputMethodHighlight(InputMethodHighlight h) { return null; }

    @Override protected FontPeer getFontPeer(String name, int style) { return null; }
    @Override public String[] getFontList() { return new String[] {"Dialog"}; }
    @Override public FontMetrics getFontMetrics(Font f) { throw missing("FontMetrics"); }

    @Override public Image getImage(String file) { return read(() -> javax.imageio.ImageIO.read(new java.io.File(file))); }
    @Override public Image getImage(URL url) { return read(() -> javax.imageio.ImageIO.read(url)); }
    @Override public Image createImage(String file) { return getImage(file); }
    @Override public Image createImage(URL url) { return getImage(url); }
    @Override public Image createImage(byte[] data, int from, int length) { return read(() -> javax.imageio.ImageIO.read(new java.io.ByteArrayInputStream(data, from, length))); }
    @Override public Image createImage(ImageProducer p) { throw missing("ImageProducer"); }
    @Override public boolean prepareImage(Image i, int width, int height, ImageObserver o) { return true; }
    @Override public int checkImage(Image i, int width, int height, ImageObserver o) { return i instanceof BufferedImage ? ImageObserver.WIDTH | ImageObserver.HEIGHT | ImageObserver.ALLBITS : ImageObserver.ERROR; }
    private interface Source { Image read() throws java.io.IOException; }
    private static Image read(Source s) { try { return s.read(); } catch (java.io.IOException e) { return null; } }

    // ---- the focus: the program's one window has it ----

    private Window window;
    private Component owner;
    @Override public KeyboardFocusManagerPeer getKeyboardFocusManagerPeer() {
        return new KeyboardFocusManagerPeer() {
            @Override public void setCurrentFocusedWindow(Window w) { window = w; }
            @Override public Window getCurrentFocusedWindow() { return window; }
            @Override public void setCurrentFocusOwner(Component c) { owner = c; }
            @Override public Component getCurrentFocusOwner() { return owner; }
            @Override public void clearGlobalFocusOwner(Window w) { owner = null; }
        };
    }
}
