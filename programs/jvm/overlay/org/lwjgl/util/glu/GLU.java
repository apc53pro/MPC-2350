package org.lwjgl.util.glu;

import java.nio.*;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.Util;

public class GLU {
    public static void gluPerspective(float angle, float aspect, float near, float far) { perspective(angle, aspect, near, far); }
    private static native void perspective(float angle, float aspect, float near, float far);
    public static void gluOrtho2D(float left, float right, float bottom, float top) { GL11.glOrtho(left, right, bottom, top, -1, 1); }
    public static String gluErrorString(int error) { return Util.translateGLErrorString(error); }
    public static void gluLookAt(float ex, float ey, float ez, float cx, float cy, float cz, float ux, float uy, float uz) {
        float[] f = unit(cx - ex, cy - ey, cz - ez), s = unit(f[1] * uz - f[2] * uy, f[2] * ux - f[0] * uz, f[0] * uy - f[1] * ux);
        float[] u = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
        FloatBuffer m = org.lwjgl.BufferUtils.createFloatBuffer(16);
        for (int i = 0; i < 3; i++) m.put(s[i]).put(u[i]).put(-f[i]).put(0);
        m.put(0).put(0).put(0).put(1).flip();
        GL11.glMultMatrix(m);
        GL11.glTranslatef(-ex, -ey, -ez);
    }
    private static float[] unit(float x, float y, float z) { float n = (float) Math.sqrt(x * x + y * y + z * z); return n == 0 ? new float[] {x, y, z} : new float[] {x / n, y / n, z / n}; }

    public static boolean gluProject(float x, float y, float z, FloatBuffer model, FloatBuffer projection, IntBuffer viewport, FloatBuffer to) {
        double[] eye = times(model, x, y, z, 1), p = times(projection, eye[0], eye[1], eye[2], eye[3]);
        if (p[3] == 0) return false;
        int v = viewport.position(), at = to.position();
        to.put(at, (float) (viewport.get(v) + (p[0] / p[3] + 1) / 2 * viewport.get(v + 2)));
        to.put(at + 1, (float) (viewport.get(v + 1) + (p[1] / p[3] + 1) / 2 * viewport.get(v + 3)));
        to.put(at + 2, (float) ((p[2] / p[3] + 1) / 2));
        return true;
    }
    private static double[] times(FloatBuffer m, double x, double y, double z, double w) {
        double[] r = new double[4];
        for (int i = 0, at = m.position(); i < 4; i++) r[i] = m.get(at + i) * x + m.get(at + 4 + i) * y + m.get(at + 8 + i) * z + m.get(at + 12 + i) * w;
        return r;
    }

    /** The GPU has no smaller versions of a texture, so this only makes the sides powers of two. */
    public static int gluBuild2DMipmaps(int target, int kept, int width, int height, int format, int type, ByteBuffer data) {
        if (width < 1 || height < 1) return 100901;         // GLU_INVALID_VALUE
        int w = side(width), h = side(height);
        if (w == width && h == height) { GL11.glTexImage2D(target, 0, kept, w, h, 0, format, type, data); return 0; }
        int size = format == GL11.GL_RGBA || format == 0x80e1 ? 4 : format == GL11.GL_RGB || format == 0x80e0 ? 3 : format == GL11.GL_LUMINANCE_ALPHA ? 2 : 1;
        int unit = GL11.glGetInteger(GL11.GL_UNPACK_ALIGNMENT), row = (width * size + unit - 1) / unit * unit, out = (w * size + unit - 1) / unit * unit;
        ByteBuffer b = org.lwjgl.BufferUtils.createByteBuffer(out * h);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < size; k++) b.put(y * out + x * size + k, data.get(data.position() + y * height / h * row + x * width / w * size + k));
        GL11.glTexImage2D(target, 0, kept, w, h, 0, format, type, b);
        return 0;
    }
    private static int side(int n) { int v = Integer.highestOneBit(Math.min(n, 1024)); return v < 1024 && n > v && n - v >= v / 2 ? 2 * v : v; }       // the nearest, 3 becomes 4

    /** From the screen back into the world: the inverse of projection * model. */
    public static boolean gluUnProject(float x, float y, float z, FloatBuffer model, FloatBuffer projection, IntBuffer viewport, FloatBuffer to) {
        double[][] a = new double[4][5];
        for (int row = 0; row < 4; row++) for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++) a[row][c] += (double) projection.get(projection.position() + 4 * k + row) * model.get(model.position() + 4 * c + k);
        int v = viewport.position();
        a[0][4] = (x - viewport.get(v)) / (double) viewport.get(v + 2) * 2 - 1;
        a[1][4] = (y - viewport.get(v + 1)) / (double) viewport.get(v + 3) * 2 - 1;
        a[2][4] = z * 2.0 - 1;
        a[3][4] = 1;
        for (int c = 0; c < 4; c++) {
            int best = c;
            for (int r = c + 1; r < 4; r++) if (Math.abs(a[r][c]) > Math.abs(a[best][c])) best = r;
            double[] row = a[best];
            a[best] = a[c];
            a[c] = row;
            if (row[c] == 0) return false;
            for (int r = 0; r < 4; r++) if (r != c) { double by = a[r][c] / row[c]; for (int k = c; k < 5; k++) a[r][k] -= by * row[k]; }
        }
        double w = a[3][4] / a[3][3];
        if (w == 0) return false;
        for (int i = 0; i < 3; i++) to.put(to.position() + i, (float) (a[i][4] / a[i][i] / w));
        return true;
    }
}
