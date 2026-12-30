/* Plain GL state, limits and strings. */
#include "r_metal.h"

static bool *Mgl_Cap(GLenum c) {
    static bool other;
    switch (c) {
        case GL_BLEND: return &mgl.blend;
        case GL_CULL_FACE: return &mgl.cull;
        case GL_DEPTH_TEST: return &mgl.depthTest;
        case GL_SCISSOR_TEST: return &mgl.scissor;
        case GL_POLYGON_OFFSET_FILL: return &mgl.poly;
        case GL_SAMPLE_ALPHA_TO_COVERAGE: return &mgl.a2c;
        default: Mgl_Once("capability", c); return &other;
    }
}
void glEnable(GLenum c) { *Mgl_Cap(c) = true; }
void glDisable(GLenum c) { *Mgl_Cap(c) = false; }
GLboolean glIsEnabled(GLenum c) { return *Mgl_Cap(c); }
void glBlendFunc(GLenum s, GLenum d) {
    mgl.src = s;
    mgl.dst = d;
}
void glBlendEquation(GLenum e) { mgl.eq = e; }
void glDepthMask(GLboolean on) { mgl.dmask = on; }
void glDepthFunc(GLenum f) { mgl.dfunc = f; }
void glColorMask(GLboolean r, GLboolean gr, GLboolean b, GLboolean a) {
    mgl.cmask[0] = r;
    mgl.cmask[1] = gr;
    mgl.cmask[2] = b;
    mgl.cmask[3] = a;
}
void glCullFace(GLenum f) { mgl.cullf = f; }
void glPolygonOffset(GLfloat f, GLfloat u) {
    mgl.polyFactor = f;
    mgl.polyUnits = u;
}
void glClearColor(GLfloat r, GLfloat gr, GLfloat b, GLfloat a) {
    mgl.clear[0] = r;
    mgl.clear[1] = gr;
    mgl.clear[2] = b;
    mgl.clear[3] = a;
}
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    mgl.vp[0] = x;
    mgl.vp[1] = y;
    mgl.vp[2] = w;
    mgl.vp[3] = h;
}
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    mgl.sc[0] = x;
    mgl.sc[1] = y;
    mgl.sc[2] = w;
    mgl.sc[3] = h;
}
GLenum glGetError(void) { return GL_NO_ERROR; }
static char const *const k_ext[] = { "GL_ARB_timer_query", "GL_EXT_texture_filter_anisotropic",
    "GL_EXT_texture_compression_s3tc" };
void glGetIntegerv(GLenum name, GLint *v) {
    switch (name) {
        case GL_DRAW_FRAMEBUFFER_BINDING: *v = mgl.drawFbo; break;
        case GL_READ_FRAMEBUFFER_BINDING: *v = mgl.readFbo; break;
        case GL_VIEWPORT: memcpy(v, mgl.vp, 16); break;
        case GL_SCISSOR_BOX: memcpy(v, mgl.sc, 16); break;
        case GL_MAX_TEXTURE_SIZE: *v = 16384; break;
        case GL_NUM_EXTENSIONS: *v = 3; break;
        case GL_SAMPLES:
        case GL_SAMPLE_BUFFERS: *v = 0; break;
        case GL_BLEND_SRC_RGB:
        case GL_BLEND_SRC_ALPHA: *v = mgl.src; break;
        case GL_BLEND_DST_RGB:
        case GL_BLEND_DST_ALPHA: *v = mgl.dst; break;
        case GL_CURRENT_PROGRAM: *v = mgl.prog; break;
        case GL_TEXTURE_BINDING_2D: *v = mgl.units[mgl.unit]; break;
        case GL_DEPTH_WRITEMASK: *v = mgl.dmask; break;
        default: Mgl_Once("glGetIntegerv", name); *v = 0;
    }
}
void glGetFloatv(GLenum name, GLfloat *v) {
    if (name == GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT)
        *v = 16;
    else {
        Mgl_Once("glGetFloatv", name);
        *v = 0;
    }
}
GLubyte const *glGetString(GLenum name) {
    static char dev[128];
    if (!dev[0])
        strlcpy(dev, mgl.dev.name.UTF8String, sizeof(dev));
    return (GLubyte const *)(name == GL_VENDOR                     ? "Apple"
                             : name == GL_RENDERER                 ? dev
                             : name == GL_VERSION                  ? "3.2 (Metal)"
                             : name == GL_SHADING_LANGUAGE_VERSION ? "1.50 (Metal)"
                                                                   : "");
}
GLubyte const *glGetStringi(GLenum name, GLuint i) {
    (void)name;
    return (GLubyte const *)(i < 3 ? k_ext[i] : "");
}

/* The renderer's profiler: a query is the GPU time of the command buffer it ended in. */
void glGenQueries(GLsizei n, GLuint *out) {
    static GLuint next = 1;
    for (int i = 0; i < n; i++)
        out[i] = 1 + next++ % 62;
}
void glDeleteQueries(GLsizei n, GLuint const *ids) {
    (void)n;
    (void)ids;
}
void glBeginQuery(GLenum t, GLuint id) {
    (void)t;
    mgl.activeQuery = id;
}
void glEndQuery(GLenum t) {
    (void)t;
    Mgl_NeedCommands();
    mgl.querySerial[mgl.activeQuery % 64] = mgl.serial;
}
void glGetQueryiv(GLenum t, GLenum n, GLint *v) {
    (void)t;
    (void)n;
    *v = 64;
}
void glGetQueryObjectuiv(GLuint id, GLenum n, GLuint *v) {
    (void)n;
    *v = atomic_load(&mgl.done) >= mgl.querySerial[id % 64];
}
void glGetQueryObjectui64v(GLuint id, GLenum n, GLuint64 *v) {
    (void)n;
    uint64_t const s = mgl.querySerial[id % 64];
    *v = atomic_load(&g_gpuSerial[s % 64]) == s ? atomic_load(&g_gpuNs[s % 64]) : UINT64_MAX;
}

SDL_bool SDL_GL_ExtensionSupported(char const *name) {
    for (int i = 0; i < 3; i++)
        if (!strcmp(name, k_ext[i]))
            return SDL_TRUE;
    return SDL_FALSE;
}
