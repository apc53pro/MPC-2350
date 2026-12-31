package vm.awt;

import java.awt.*;
import java.awt.image.BufferedImage;
import java.util.Locale;

/** One screen of 640 x 480, and one font. */
public final class ScreenEnvironment extends GraphicsEnvironment {
    @Override public GraphicsDevice[] getScreenDevices() { return new GraphicsDevice[] {getDefaultScreenDevice()}; }
    @Override public GraphicsDevice getDefaultScreenDevice() { return Screen.device; }
    @Override public Graphics2D createGraphics(BufferedImage image) { return new ImagePen(image); }
    @Override public Font[] getAllFonts() { return new Font[] {new Font("Dialog", Font.PLAIN, 12)}; }
    @Override public String[] getAvailableFontFamilyNames() { return new String[] {"Dialog"}; }
    @Override public String[] getAvailableFontFamilyNames(Locale l) { return getAvailableFontFamilyNames(); }
}
