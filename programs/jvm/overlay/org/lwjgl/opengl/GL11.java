package org.lwjgl.opengl;

import java.nio.*;
import org.lwjgl.Memory;

/** OpenGL 1.1. The work is done in C (src/gl.c); here buffers are checked as LWJGL does. */
public final class GL11 {
    private GL11() {}
    public static final int
        GL_POINTS = 0x0, GL_LINES = 0x1, GL_LINE_LOOP = 0x2, GL_LINE_STRIP = 0x3, GL_TRIANGLES = 0x4, GL_TRIANGLE_STRIP = 0x5, GL_TRIANGLE_FAN = 0x6,
        GL_QUADS = 0x7, GL_QUAD_STRIP = 0x8, GL_POLYGON = 0x9, GL_NEVER = 0x200, GL_LESS = 0x201, GL_EQUAL = 0x202, GL_LEQUAL = 0x203,
        GL_GREATER = 0x204, GL_NOTEQUAL = 0x205, GL_GEQUAL = 0x206, GL_ALWAYS = 0x207, GL_ZERO = 0x0, GL_ONE = 0x1, GL_SRC_COLOR = 0x300,
        GL_ONE_MINUS_SRC_COLOR = 0x301, GL_SRC_ALPHA = 0x302, GL_ONE_MINUS_SRC_ALPHA = 0x303, GL_DST_ALPHA = 0x304, GL_ONE_MINUS_DST_ALPHA = 0x305,
        GL_DST_COLOR = 0x306, GL_ONE_MINUS_DST_COLOR = 0x307, GL_FALSE = 0x0, GL_TRUE = 0x1, GL_BYTE = 0x1400, GL_UNSIGNED_BYTE = 0x1401,
        GL_SHORT = 0x1402, GL_UNSIGNED_SHORT = 0x1403, GL_INT = 0x1404, GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406, GL_DOUBLE = 0x140a,
        GL_FRONT = 0x404, GL_BACK = 0x405, GL_FRONT_AND_BACK = 0x408, GL_CW = 0x900, GL_CCW = 0x901, GL_NO_ERROR = 0x0, GL_INVALID_ENUM = 0x500,
        GL_INVALID_VALUE = 0x501, GL_INVALID_OPERATION = 0x502, GL_STACK_OVERFLOW = 0x503, GL_STACK_UNDERFLOW = 0x504, GL_OUT_OF_MEMORY = 0x505,
        GL_EXP = 0x800, GL_EXP2 = 0x801, GL_CURRENT_COLOR = 0xb00, GL_POINT_SIZE = 0xb11, GL_LINE_SMOOTH = 0xb20, GL_LINE_WIDTH = 0xb21,
        GL_LIST_BASE = 0xb32, GL_CULL_FACE = 0xb44, GL_LIGHTING = 0xb50, GL_LIGHT_MODEL_TWO_SIDE = 0xb52, GL_LIGHT_MODEL_AMBIENT = 0xb53,
        GL_SHADE_MODEL = 0xb54, GL_COLOR_MATERIAL = 0xb57, GL_FOG = 0xb60, GL_FOG_DENSITY = 0xb62, GL_FOG_START = 0xb63, GL_FOG_END = 0xb64,
        GL_FOG_MODE = 0xb65, GL_FOG_COLOR = 0xb66, GL_DEPTH_TEST = 0xb71, GL_DEPTH_WRITEMASK = 0xb72, GL_DEPTH_CLEAR_VALUE = 0xb73,
        GL_DEPTH_FUNC = 0xb74, GL_STENCIL_TEST = 0xb90, GL_MATRIX_MODE = 0xba0, GL_NORMALIZE = 0xba1, GL_VIEWPORT = 0xba2,
        GL_MODELVIEW_STACK_DEPTH = 0xba3, GL_PROJECTION_STACK_DEPTH = 0xba4, GL_TEXTURE_STACK_DEPTH = 0xba5, GL_MODELVIEW_MATRIX = 0xba6,
        GL_PROJECTION_MATRIX = 0xba7, GL_TEXTURE_MATRIX = 0xba8, GL_ALPHA_TEST = 0xbc0, GL_DITHER = 0xbd0, GL_BLEND_DST = 0xbe0, GL_BLEND_SRC = 0xbe1,
        GL_BLEND = 0xbe2, GL_SCISSOR_BOX = 0xc10, GL_SCISSOR_TEST = 0xc11, GL_COLOR_CLEAR_VALUE = 0xc22, GL_PERSPECTIVE_CORRECTION_HINT = 0xc50,
        GL_POINT_SMOOTH_HINT = 0xc51, GL_LINE_SMOOTH_HINT = 0xc52, GL_FOG_HINT = 0xc54, GL_TEXTURE_GEN_S = 0xc60, GL_TEXTURE_GEN_T = 0xc61,
        GL_TEXTURE_GEN_R = 0xc62, GL_TEXTURE_GEN_Q = 0xc63, GL_UNPACK_ROW_LENGTH = 0xcf2, GL_UNPACK_SKIP_ROWS = 0xcf3, GL_UNPACK_SKIP_PIXELS = 0xcf4,
        GL_UNPACK_ALIGNMENT = 0xcf5, GL_PACK_ROW_LENGTH = 0xd02, GL_PACK_SKIP_ROWS = 0xd03, GL_PACK_SKIP_PIXELS = 0xd04, GL_PACK_ALIGNMENT = 0xd05,
        GL_MAX_TEXTURE_SIZE = 0xd33, GL_MAX_MODELVIEW_STACK_DEPTH = 0xd36, GL_DEPTH_BITS = 0xd56, GL_TEXTURE_1D = 0xde0, GL_TEXTURE_2D = 0xde1,
        GL_TEXTURE_WIDTH = 0x1000, GL_TEXTURE_HEIGHT = 0x1001, GL_DONT_CARE = 0x1100, GL_FASTEST = 0x1101, GL_NICEST = 0x1102, GL_AMBIENT = 0x1200,
        GL_DIFFUSE = 0x1201, GL_SPECULAR = 0x1202, GL_POSITION = 0x1203, GL_AMBIENT_AND_DIFFUSE = 0x1602, GL_COMPILE = 0x1300,
        GL_COMPILE_AND_EXECUTE = 0x1301, GL_MODELVIEW = 0x1700, GL_PROJECTION = 0x1701, GL_TEXTURE = 0x1702, GL_COLOR = 0x1800,
        GL_DEPTH_COMPONENT = 0x1902, GL_ALPHA = 0x1906, GL_RGB = 0x1907, GL_RGBA = 0x1908, GL_LUMINANCE = 0x1909, GL_LUMINANCE_ALPHA = 0x190a,
        GL_POINT = 0x1b00, GL_LINE = 0x1b01, GL_FILL = 0x1b02, GL_FLAT = 0x1d00, GL_SMOOTH = 0x1d01, GL_VENDOR = 0x1f00, GL_RENDERER = 0x1f01,
        GL_VERSION = 0x1f02, GL_EXTENSIONS = 0x1f03, GL_S = 0x2000, GL_T = 0x2001, GL_R = 0x2002, GL_Q = 0x2003, GL_MODULATE = 0x2100,
        GL_DECAL = 0x2101, GL_TEXTURE_ENV_MODE = 0x2200, GL_TEXTURE_ENV = 0x2300, GL_EYE_LINEAR = 0x2400, GL_OBJECT_LINEAR = 0x2401,
        GL_SPHERE_MAP = 0x2402, GL_TEXTURE_GEN_MODE = 0x2500, GL_OBJECT_PLANE = 0x2501, GL_EYE_PLANE = 0x2502, GL_NEAREST = 0x2600, GL_LINEAR = 0x2601,
        GL_NEAREST_MIPMAP_NEAREST = 0x2700, GL_LINEAR_MIPMAP_NEAREST = 0x2701, GL_NEAREST_MIPMAP_LINEAR = 0x2702, GL_LINEAR_MIPMAP_LINEAR = 0x2703,
        GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_CLAMP = 0x2900,
        GL_REPEAT = 0x2901, GL_LIGHT0 = 0x4000, GL_LIGHT1 = 0x4001, GL_DEPTH_BUFFER_BIT = 0x100, GL_STENCIL_BUFFER_BIT = 0x400,
        GL_COLOR_BUFFER_BIT = 0x4000, GL_POLYGON_OFFSET_FILL = 0x8037, GL_RGB5_A1 = 0x8057, GL_RGB8 = 0x8051, GL_RGBA8 = 0x8058,
        GL_PROXY_TEXTURE_2D = 0x8064, GL_TEXTURE_BINDING_2D = 0x8069, GL_VERTEX_ARRAY = 0x8074, GL_NORMAL_ARRAY = 0x8075, GL_COLOR_ARRAY = 0x8076,
        GL_TEXTURE_COORD_ARRAY = 0x8078;

    // ---- state ----

    public static native void glEnable(int what);
    public static native void glDisable(int what);
    public static native boolean glIsEnabled(int what);
    public static native void glBlendFunc(int from, int to);
    public static native void glAlphaFunc(int function, float limit);
    public static native void glDepthFunc(int function);
    public static native void glDepthMask(boolean on);
    public static native void glColorMask(boolean red, boolean green, boolean blue, boolean alpha);
    public static native void glCullFace(int face);
    public static native void glFrontFace(int direction);
    public static native void glShadeModel(int model);
    public static native void glLineWidth(float width);
    public static native void glPointSize(float size);
    public static native void glViewport(int x, int y, int width, int height);
    public static native void glScissor(int x, int y, int width, int height);
    public static native void glClear(int what);
    public static native void glClearColor(float red, float green, float blue, float alpha);
    private static native void clearDepth(float depth);
    public static void glClearDepth(double depth) { clearDepth((float) depth); }
    public static native int glGetError();
    public static void glFlush() {}
    public static void glFinish() {}
    public static void glHint(int what, int how) {}
    public static native void glColor4f(float red, float green, float blue, float alpha);
    public static void glColor3f(float red, float green, float blue) { glColor4f(red, green, blue, 1); }
    public static void glColor3d(double red, double green, double blue) { glColor4f((float) red, (float) green, (float) blue, 1); }
    public static void glColor4d(double red, double green, double blue, double alpha) { glColor4f((float) red, (float) green, (float) blue, (float) alpha); }
    public static void glColor3b(byte red, byte green, byte blue) { glColor4b(red, green, blue, (byte) 127); }
    public static void glColor4b(byte red, byte green, byte blue, byte alpha) { glColor4f(red / 127f, green / 127f, blue / 127f, alpha / 127f); }
    public static void glColor3ub(byte red, byte green, byte blue) { glColor4ub(red, green, blue, (byte) 255); }
    public static void glColor4ub(byte red, byte green, byte blue, byte alpha) { glColor4f((red & 255) / 255f, (green & 255) / 255f, (blue & 255) / 255f, (alpha & 255) / 255f); }

    static native void unit(int texture);
    static native void clientUnit(int texture);
    static native void light(float s, float t);
    public static native void glNormal3f(float x, float y, float z);
    public static void glNormal3b(byte x, byte y, byte z) { glNormal3f(x / 127f, y / 127f, z / 127f); }
    public static void glNormal3d(double x, double y, double z) { glNormal3f((float) x, (float) y, (float) z); }
    public static void glNormal3i(int x, int y, int z) { glNormal3f(x / 2147483647f, y / 2147483647f, z / 2147483647f); }

    // Two lamps far away, fog. Made-up texture coordinates draw nothing yet; glEnable says so.
    private static native void lamp(int which, int name, float a, float b, float c, float d);       // which: a lamp, GL_LIGHT_MODEL_AMBIENT for all, GL_AMBIENT_AND_DIFFUSE for the material, GL_COLOR_MATERIAL for what of it is the color
    private static void lamp(int which, int name, FloatBuffer v) { Memory.at(v, 4); int p = v.position(); lamp(which, name, v.get(p), v.get(p + 1), v.get(p + 2), v.get(p + 3)); }
    public static void glColorMaterial(int face, int mode) { lamp(0xb57, mode, 0, 0, 0, 0); }
    public static void glLight(int light, int name, FloatBuffer v) { lamp(light, name, v); }
    public static void glLightf(int light, int name, float v) { lamp(light, name, v, 0, 0, 0); }
    public static void glLighti(int light, int name, int v) { lamp(light, name, v, 0, 0, 0); }
    public static void glLightModel(int name, FloatBuffer v) { lamp(GL_LIGHT_MODEL_AMBIENT, name, v); }
    public static void glLightModeli(int name, int v) { lamp(GL_LIGHT_MODEL_AMBIENT, name, v, 0, 0, 0); }
    public static void glLightModelf(int name, float v) { lamp(GL_LIGHT_MODEL_AMBIENT, name, v, 0, 0, 0); }
    public static void glMaterial(int face, int name, FloatBuffer v) { lamp(GL_AMBIENT_AND_DIFFUSE, name, v); }
    public static void glMaterialf(int face, int name, float v) {}
    private static native void fog(int name, float a, float b, float c, float d, int whole);
    public static void glFog(int name, FloatBuffer v) { Memory.at(v, 4); int p = v.position(); fog(name, v.get(p), v.get(p + 1), v.get(p + 2), v.get(p + 3), (int) v.get(p)); }
    public static void glFogf(int name, float v) { fog(name, v, 0, 0, 0, (int) v); }
    public static void glFogi(int name, int v) { fog(name, v, 0, 0, 0, v); }
    public static void glTexGen(int coordinate, int name, FloatBuffer v) { Memory.at(v, 4); }
    public static void glTexGeni(int coordinate, int name, int v) {}
    private static native void environment(int name, int v);
    public static void glTexEnvi(int target, int name, int v) { environment(name, v); }
    public static void glTexEnvf(int target, int name, float v) { environment(name, (int) v); }

    public static native void glPolygonOffset(float factor, float units);

    // Not drawn yet, and said once.
    private static native void later(int number, String name);
    public static void glPolygonMode(int face, int mode) { if (mode != GL_FILL) later(3, "glPolygonMode"); }
    public static void glDepthRange(double near, double far) { if (near != 0 || far != 1) later(4, "glDepthRange"); }
    public static void glStencilFunc(int function, int value, int mask) { later(5, "glStencilFunc"); }
    public static void glStencilOp(int fail, int depthFail, int pass) { later(6, "glStencilOp"); }
    public static void glStencilMask(int mask) {}
    public static void glClearStencil(int value) {}
    public static void glClipPlane(int plane, DoubleBuffer equation) { Memory.at(equation, 4); later(7, "glClipPlane"); }
    public static void glLineStipple(int factor, short pattern) { later(8, "glLineStipple"); }
    public static void glLogicOp(int operation) { later(9, "glLogicOp"); }

    public static final int GL_CURRENT_BIT = 1, GL_POINT_BIT = 2, GL_LINE_BIT = 4, GL_POLYGON_BIT = 8, GL_LIGHTING_BIT = 0x40, GL_FOG_BIT = 0x80, GL_VIEWPORT_BIT = 0x800, GL_TRANSFORM_BIT = 0x1000, GL_ENABLE_BIT = 0x2000,
        GL_LIST_BIT = 0x20000, GL_TEXTURE_BIT = 0x40000, GL_SCISSOR_BIT = 0x80000, GL_ALL_ATTRIB_BITS = 0xfffff, GL_REPLACE = 0x1e01, GL_ADD = 0x104,
        GL_V2F = 0x2a20, GL_V3F = 0x2a21, GL_C4UB_V2F = 0x2a22, GL_C4UB_V3F = 0x2a23, GL_C3F_V3F = 0x2a24, GL_N3F_V3F = 0x2a25, GL_C4F_N3F_V3F = 0x2a26, GL_T2F_V3F = 0x2a27, GL_T4F_V4F = 0x2a28,
        GL_T2F_C4UB_V3F = 0x2a29, GL_T2F_C3F_V3F = 0x2a2a, GL_T2F_N3F_V3F = 0x2a2b, GL_T2F_C4F_N3F_V3F = 0x2a2c, GL_T4F_C4F_N3F_V4F = 0x2a2d;
    public static native void glPushAttrib(int groups);
    public static native void glPopAttrib();

    // ---- matrices ----

    public static native void glMatrixMode(int mode);
    public static native void glLoadIdentity();
    public static native void glPushMatrix();
    public static native void glPopMatrix();
    public static native void glTranslatef(float x, float y, float z);
    public static native void glRotatef(float angle, float x, float y, float z);
    public static native void glScalef(float x, float y, float z);
    public static void glTranslated(double x, double y, double z) { glTranslatef((float) x, (float) y, (float) z); }
    public static void glRotated(double angle, double x, double y, double z) { glRotatef((float) angle, (float) x, (float) y, (float) z); }
    public static void glScaled(double x, double y, double z) { glScalef((float) x, (float) y, (float) z); }
    private static native void ortho(float left, float right, float bottom, float top, float near, float far);
    private static native void frustum(float left, float right, float bottom, float top, float near, float far);
    public static void glOrtho(double left, double right, double bottom, double top, double near, double far) { ortho((float) left, (float) right, (float) bottom, (float) top, (float) near, (float) far); }
    public static void glFrustum(double left, double right, double bottom, double top, double near, double far) { frustum((float) left, (float) right, (float) bottom, (float) top, (float) near, (float) far); }
    private static native void matrix(int at, boolean replace);
    public static void glLoadMatrix(FloatBuffer m) { matrix(Memory.at(m, 16), true); }
    public static void glMultMatrix(FloatBuffer m) { matrix(Memory.at(m, 16), false); }

    // ---- vertices ----

    private static Buffer vertices, colors, normals;           // kept from the collector while C knows where they lie
    private static final Buffer[] coordinates = new Buffer[2];              // of each texture unit
    private static void coordinates(Buffer b) { coordinates[glGetInteger(0x84e1) & 1] = b; }             // GL_CLIENT_ACTIVE_TEXTURE
    private static native void array(int which, int size, int type, int stride, int at, int bytes);
    private static void array(int which, int size, int type, int stride, Buffer b) { array(which, size, type, stride, Memory.at(b), Memory.bytes(b)); }
    private static void offset() { throw new OpenGLException("Cannot use offsets when Array Buffer Object is disabled"); }
    public static void glVertexPointer(int size, int stride, FloatBuffer b) { array(GL_VERTEX_ARRAY, size, GL_FLOAT, stride, b); vertices = b; }
    public static void glVertexPointer(int size, int stride, IntBuffer b) { array(GL_VERTEX_ARRAY, size, GL_INT, stride, b); vertices = b; }
    public static void glVertexPointer(int size, int stride, ShortBuffer b) { array(GL_VERTEX_ARRAY, size, GL_SHORT, stride, b); vertices = b; }
    public static void glVertexPointer(int size, int stride, DoubleBuffer b) { array(GL_VERTEX_ARRAY, size, GL_DOUBLE, stride, b); vertices = b; }
    public static void glVertexPointer(int size, int type, int stride, ByteBuffer b) { array(GL_VERTEX_ARRAY, size, type, stride, b); vertices = b; }
    public static void glVertexPointer(int size, int type, int stride, long offset) { offset(); }
    public static void glTexCoordPointer(int size, int stride, FloatBuffer b) { array(GL_TEXTURE_COORD_ARRAY, size, GL_FLOAT, stride, b); coordinates(b); }
    public static void glTexCoordPointer(int size, int stride, IntBuffer b) { array(GL_TEXTURE_COORD_ARRAY, size, GL_INT, stride, b); coordinates(b); }
    public static void glTexCoordPointer(int size, int stride, ShortBuffer b) { array(GL_TEXTURE_COORD_ARRAY, size, GL_SHORT, stride, b); coordinates(b); }
    public static void glTexCoordPointer(int size, int stride, DoubleBuffer b) { array(GL_TEXTURE_COORD_ARRAY, size, GL_DOUBLE, stride, b); coordinates(b); }
    public static void glTexCoordPointer(int size, int type, int stride, ByteBuffer b) { array(GL_TEXTURE_COORD_ARRAY, size, type, stride, b); coordinates(b); }
    public static void glTexCoordPointer(int size, int type, int stride, long offset) { offset(); }
    public static void glColorPointer(int size, int stride, FloatBuffer b) { array(GL_COLOR_ARRAY, size, GL_FLOAT, stride, b); colors = b; }
    public static void glColorPointer(int size, int stride, DoubleBuffer b) { array(GL_COLOR_ARRAY, size, GL_DOUBLE, stride, b); colors = b; }
    public static void glColorPointer(int size, boolean unsigned, int stride, ByteBuffer b) { array(GL_COLOR_ARRAY, size, unsigned ? GL_UNSIGNED_BYTE : GL_BYTE, stride, b); colors = b; }
    public static void glColorPointer(int size, int type, int stride, ByteBuffer b) { array(GL_COLOR_ARRAY, size, type, stride, b); colors = b; }
    public static void glColorPointer(int size, int type, int stride, long offset) { offset(); }
    public static void glNormalPointer(int stride, ByteBuffer b) { array(GL_NORMAL_ARRAY, 3, GL_BYTE, stride, b); normals = b; }
    public static void glNormalPointer(int stride, FloatBuffer b) { array(GL_NORMAL_ARRAY, 3, GL_FLOAT, stride, b); normals = b; }
    public static void glNormalPointer(int type, int stride, ByteBuffer b) { array(GL_NORMAL_ARRAY, 3, type, stride, b); normals = b; }
    public static void glNormalPointer(int type, int stride, long offset) { offset(); }
    /** Numbers of a vertex for each format: texture, color (-1: four bytes), normal, place. */
    private static final int[][] LAYOUTS = {{0, 0, 0, 2}, {0, 0, 0, 3}, {0, -1, 0, 2}, {0, -1, 0, 3}, {0, 3, 0, 3}, {0, 0, 3, 3}, {0, 4, 3, 3}, {2, 0, 0, 3}, {4, 0, 0, 4}, {2, -1, 0, 3}, {2, 3, 0, 3}, {2, 0, 3, 3}, {2, 4, 3, 3}, {4, 4, 3, 4}};
    private static void interleaved(int format, int stride, Buffer b) {
        if (format < GL_V2F || format > GL_T4F_C4F_N3F_V4F) throw new IllegalArgumentException("unknown format " + format);
        int[] n = LAYOUTS[format - GL_V2F];
        int color = 4 * n[0], normal = color + 4 * Math.abs(n[1] == -1 ? 1 : n[1]), place = normal + 4 * n[2], at = Memory.at(b), bytes = Memory.bytes(b);
        if (stride == 0) stride = place + 4 * n[3];
        if (n[0] > 0) { array(GL_TEXTURE_COORD_ARRAY, n[0], GL_FLOAT, stride, at, bytes); coordinates(b); glEnableClientState(GL_TEXTURE_COORD_ARRAY); } else glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        if (n[1] != 0) { array(GL_COLOR_ARRAY, n[1] < 0 ? 4 : n[1], n[1] < 0 ? GL_UNSIGNED_BYTE : GL_FLOAT, stride, at + color, Math.max(0, bytes - color)); colors = b; glEnableClientState(GL_COLOR_ARRAY); } else glDisableClientState(GL_COLOR_ARRAY);
        if (n[2] != 0) { array(GL_NORMAL_ARRAY, 3, GL_FLOAT, stride, at + normal, Math.max(0, bytes - normal)); normals = b; glEnableClientState(GL_NORMAL_ARRAY); } else glDisableClientState(GL_NORMAL_ARRAY);
        array(GL_VERTEX_ARRAY, n[3], GL_FLOAT, stride, at + place, Math.max(0, bytes - place));
        vertices = b;
        glEnableClientState(GL_VERTEX_ARRAY);
    }
    public static void glInterleavedArrays(int format, int stride, ByteBuffer b) { interleaved(format, stride, b); }
    public static void glInterleavedArrays(int format, int stride, FloatBuffer b) { interleaved(format, stride, b); }
    public static native void glEnableClientState(int which);
    public static native void glDisableClientState(int which);
    public static native void glDrawArrays(int mode, int first, int count);
    private static native void elements(int mode, int count, int type, int at, int bytes);
    public static void glDrawElements(int mode, ByteBuffer b) { elements(mode, b.remaining(), GL_UNSIGNED_BYTE, Memory.at(b), Memory.bytes(b)); }
    public static void glDrawElements(int mode, ShortBuffer b) { elements(mode, b.remaining(), GL_UNSIGNED_SHORT, Memory.at(b), Memory.bytes(b)); }
    public static void glDrawElements(int mode, IntBuffer b) { elements(mode, b.remaining(), GL_UNSIGNED_INT, Memory.at(b), Memory.bytes(b)); }
    public static void glDrawElements(int mode, int count, int type, long offset) { throw new OpenGLException("Cannot use offsets when Element Array Buffer Object is disabled"); }
    public static native void glBegin(int mode);
    public static native void glEnd();
    public static native void glVertex3f(float x, float y, float z);
    public static native void glTexCoord2f(float s, float t);
    public static void glVertex4f(float x, float y, float z, float w) { glVertex3f(x / w, y / w, z / w); }
    public static void glVertex2f(float x, float y) { glVertex3f(x, y, 0); }
    public static void glVertex2i(int x, int y) { glVertex3f(x, y, 0); }
    public static void glVertex2d(double x, double y) { glVertex3f((float) x, (float) y, 0); }
    public static void glVertex3i(int x, int y, int z) { glVertex3f(x, y, z); }
    public static void glVertex3d(double x, double y, double z) { glVertex3f((float) x, (float) y, (float) z); }
    public static void glTexCoord1f(float s) { glTexCoord2f(s, 0); }
    public static void glTexCoord3f(float s, float t, float r) { glTexCoord2f(s, t); }
    public static void glTexCoord2d(double s, double t) { glTexCoord2f((float) s, (float) t); }
    public static void glRecti(int x1, int y1, int x2, int y2) { glRectf(x1, y1, x2, y2); }
    public static void glRectd(double x1, double y1, double x2, double y2) { glRectf((float) x1, (float) y1, (float) x2, (float) y2); }
    public static void glRectf(float x1, float y1, float x2, float y2) { glBegin(GL_POLYGON); glVertex2f(x1, y1); glVertex2f(x2, y1); glVertex2f(x2, y2); glVertex2f(x1, y2); glEnd(); }

    // ---- display lists ----

    public static native int glGenLists(int count);
    public static native void glNewList(int list, int mode);
    public static native void glEndList();
    public static native void glDeleteLists(int first, int count);
    public static native boolean glIsList(int list);
    public static native void glCallList(int list);
    public static native void glListBase(int base);
    private static native void lists(int count, int type, int at);
    public static void glCallLists(IntBuffer b) { lists(b.remaining(), GL_UNSIGNED_INT, Memory.at(b)); }
    public static void glCallLists(ShortBuffer b) { lists(b.remaining(), GL_UNSIGNED_SHORT, Memory.at(b)); }
    public static void glCallLists(ByteBuffer b) { lists(b.remaining(), GL_UNSIGNED_BYTE, Memory.at(b)); }

    // ---- textures and pictures ----

    public static native int glGenTextures();
    public static void glGenTextures(IntBuffer b) { Memory.at(b); for (int i = b.position(); i < b.limit(); i++) b.put(i, glGenTextures()); }
    public static native void glDeleteTextures(int texture);
    public static void glDeleteTextures(IntBuffer b) { Memory.at(b); for (int i = b.position(); i < b.limit(); i++) glDeleteTextures(b.get(i)); }
    public static native void glBindTexture(int target, int texture);
    public static native void glTexParameteri(int target, int name, int value);
    public static void glTexParameterf(int target, int name, float value) { glTexParameteri(target, name, (int) value); }
    public static void glTexParameter(int target, int name, FloatBuffer v) { Memory.at(v, 4); }
    public static void glTexParameter(int target, int name, IntBuffer v) { Memory.at(v, 4); }
    public static void glPixelStoref(int name, float value) { glPixelStorei(name, (int) value); }
    public static native boolean glIsTexture(int texture);
    public static native int glGetTexLevelParameteri(int target, int level, int name);
    private static native void picture(int target, int level, int format, int type, int at, int bytes);
    public static void glGetTexImage(int target, int level, int format, int type, ByteBuffer b) { picture(target, level, format, type, Memory.at(b), Memory.bytes(b)); }
    public static void glGetTexImage(int target, int level, int format, int type, IntBuffer b) { picture(target, level, format, type, Memory.at(b), Memory.bytes(b)); }
    /** The sides must be powers of two. */
    public static void glCopyTexImage2D(int target, int level, int kept, int x, int y, int width, int height, int border) {
        glTexImage2D(target, level, kept, width, height, border, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glCopyTexSubImage2D(target, level, 0, 0, x, y, width, height);
    }
    public static native void glPixelStorei(int name, int value);
    private static native void image(int target, int level, int width, int height, int border, int format, int type, int at, int bytes);
    private static void image(int target, int level, int width, int height, int border, int format, int type, Buffer b) { image(target, level, width, height, border, format, type, b == null ? 0 : Memory.at(b), b == null ? 0 : Memory.bytes(b)); }
    public static void glTexImage2D(int target, int level, int kept, int width, int height, int border, int format, int type, ByteBuffer b) { image(target, level, width, height, border, format, type, b); }
    public static void glTexImage2D(int target, int level, int kept, int width, int height, int border, int format, int type, IntBuffer b) { image(target, level, width, height, border, format, type, b); }
    private static native void part(int target, int level, int x, int y, int width, int height, int format, int type, int at, int bytes);
    public static void glTexSubImage2D(int target, int level, int x, int y, int width, int height, int format, int type, ByteBuffer b) { part(target, level, x, y, width, height, format, type, Memory.at(b), Memory.bytes(b)); }
    public static void glTexSubImage2D(int target, int level, int x, int y, int width, int height, int format, int type, IntBuffer b) { part(target, level, x, y, width, height, format, type, Memory.at(b), Memory.bytes(b)); }
    public static native void glCopyTexSubImage2D(int target, int level, int x, int y, int fromX, int fromY, int width, int height);
    private static native void read(int x, int y, int width, int height, int format, int type, int at, int bytes);
    public static void glReadPixels(int x, int y, int width, int height, int format, int type, ByteBuffer b) { read(x, y, width, height, format, type, Memory.at(b), Memory.bytes(b)); }
    public static void glReadPixels(int x, int y, int width, int height, int format, int type, IntBuffer b) { read(x, y, width, height, format, type, Memory.at(b), Memory.bytes(b)); }
    public static void glReadBuffer(int which) {}
    public static void glDrawBuffer(int which) {}

    // ---- questions ----

    private static native void get(int name, int at, boolean floats);
    public static void glGetFloat(int name, FloatBuffer b) { get(name, Memory.at(b, 16), true); }
    public static void glGetInteger(int name, IntBuffer b) { get(name, Memory.at(b, 16), false); }
    public static native float glGetFloat(int name);
    public static native int glGetInteger(int name);
    public static boolean glGetBoolean(int name) { return glGetInteger(name) != 0; }
    public static String glGetString(int name) {
        switch (name) {
            case GL_VENDOR: return "MPC-2350";
            case GL_RENDERER: return "Nano-20K-GPU";
            case GL_VERSION: return "1.1";
            case GL_EXTENSIONS: return "GL_ARB_multitexture";
            default: return null;
        }
    }
}
