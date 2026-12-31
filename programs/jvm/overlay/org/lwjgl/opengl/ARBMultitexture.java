package org.lwjgl.opengl;

import java.nio.*;

/** Two textures: the second one is looked up at the corners only, as games light their worlds. */
public final class ARBMultitexture {
    private ARBMultitexture() {}
    public static final int GL_TEXTURE0_ARB = 0x84c0, GL_TEXTURE1_ARB = 0x84c1;
    public static void glActiveTextureARB(int texture) { GL11.unit(texture); }
    public static void glClientActiveTextureARB(int texture) { GL11.clientUnit(texture); }
    public static void glMultiTexCoord2fARB(int texture, float s, float t) { if (texture == GL_TEXTURE0_ARB) GL11.glTexCoord2f(s, t); else if (texture == GL_TEXTURE1_ARB) GL11.light(s, t); }
}
