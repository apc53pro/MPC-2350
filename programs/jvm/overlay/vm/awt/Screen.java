package vm.awt;

import java.awt.*;
import java.awt.geom.AffineTransform;
import java.awt.image.*;

final class Screen extends GraphicsConfiguration {
    static final int WIDTH = 640, HEIGHT = 480;
    static final Screen here = new Screen();
    static final GraphicsDevice device = new GraphicsDevice() {
        @Override public int getType() { return TYPE_RASTER_SCREEN; }
        @Override public String getIDstring() { return "screen"; }
        @Override public GraphicsConfiguration[] getConfigurations() { return new GraphicsConfiguration[] {here}; }
        @Override public GraphicsConfiguration getDefaultConfiguration() { return here; }
        @Override public DisplayMode getDisplayMode() { return new DisplayMode(WIDTH, HEIGHT, 16, 60); }
    };
    private Screen() {}
    @Override public GraphicsDevice getDevice() { return device; }
    @Override public ColorModel getColorModel() { return new DirectColorModel(24, 0xff0000, 0xff00, 0xff); }
    @Override public ColorModel getColorModel(int transparency) { return transparency == Transparency.OPAQUE ? getColorModel() : ColorModel.getRGBdefault(); }
    @Override public AffineTransform getDefaultTransform() { return new AffineTransform(); }
    @Override public AffineTransform getNormalizingTransform() { return new AffineTransform(); }
    @Override public Rectangle getBounds() { return new Rectangle(WIDTH, HEIGHT); }
}
