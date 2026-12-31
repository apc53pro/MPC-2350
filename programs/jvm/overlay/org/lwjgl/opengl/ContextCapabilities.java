package org.lwjgl.opengl;

/** OpenGL 1.1, and a second texture. The names are the ones that programs ask for. */
public class ContextCapabilities {
    public final boolean OpenGL11 = true;
    public boolean OpenGL12, OpenGL13, OpenGL14, OpenGL15, OpenGL20, OpenGL21, OpenGL30;
    public boolean GL_ARB_multitexture = true, GL_ARB_occlusion_query, GL_ARB_vertex_buffer_object, GL_ARB_texture_env_combine, GL_ARB_texture_non_power_of_two, GL_ARB_shader_objects, GL_ARB_vertex_shader, GL_ARB_fragment_shader,
        GL_ARB_multisample, GL_ARB_texture_compression, GL_EXT_framebuffer_object, GL_EXT_texture_filter_anisotropic, GL_EXT_texture_env_combine, GL_NV_fog_distance, GL_NV_occlusion_query;
    ContextCapabilities() {}
}
