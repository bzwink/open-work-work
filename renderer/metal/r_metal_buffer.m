/* GL buffer and vertex array objects. */
#include "r_metal.h"

#define GEN(fn, arr, max, make)                                                                                        \
    void fn(GLsizei n, GLuint *out) {                                                                                  \
        static GLuint hint = 1;                                                                                        \
        for (int i = 0; i < n; i++) {                                                                                  \
            GLuint k = 0;                                                                                              \
            for (GLuint t = 0; t < max; t++) {                                                                         \
                GLuint c = hint;                                                                                       \
                hint = hint + 1 < max ? hint + 1 : 1;                                                                  \
                if (!arr[c]) {                                                                                         \
                    k = c;                                                                                             \
                    break;                                                                                             \
                }                                                                                                      \
            }                                                                                                          \
            if (!k) {                                                                                                  \
                fprintf(stderr, "Metal: out of names\n");                                                              \
                abort();                                                                                               \
            }                                                                                                          \
            arr[k] = make;                                                                                             \
            out[i] = k;                                                                                                \
        }                                                                                                              \
    }
MglTexture *Mgl_NewTexObject(void) {
    MglTexture *t = [MglTexture new];
    t->minf = GL_NEAREST_MIPMAP_LINEAR;
    t->magf = GL_LINEAR;
    t->wrapS = t->wrapT = GL_REPEAT;
    t->maxLevel = 1000;
    t->aniso = 1;
    return t;
}
static MglArray *Mgl_NewArray(void) {
    MglArray *a = [MglArray new];
    a->dirty = true;
    return a;
}
GEN(glGenBuffers, g_buf, MGL_IDS, [MglBuffer new])
GEN(glGenTextures, g_tex, MGL_IDS, Mgl_NewTexObject())
GEN(glGenVertexArrays, g_vao, MGL_IDS, Mgl_NewArray())
GEN(glGenFramebuffers, g_fbo, 4096, [MglFramebuffer new])
GEN(glGenRenderbuffers, g_rb, 4096, Mgl_NewTexObject())
static GLuint *Mgl_BufferBinding(GLenum target) {
    switch (target) {
        case GL_ARRAY_BUFFER: return &mgl.array;
        case GL_ELEMENT_ARRAY_BUFFER: return g_vao[mgl.vao] ? &g_vao[mgl.vao]->elements : &mgl.elements_;
        case GL_COPY_READ_BUFFER: return &mgl.copyRead;
        case GL_PIXEL_UNPACK_BUFFER: return &mgl.unpack;
        case GL_PIXEL_PACK_BUFFER: return &mgl.pack;
        default: Mgl_Once("buffer target", target); return &mgl.copyRead;
    }
}
void glBindBuffer(GLenum target, GLuint id) { *Mgl_BufferBinding(target) = id; }
void glBindVertexArray(GLuint id) { mgl.vao = id; }
void glDeleteBuffers(GLsizei n, GLuint const *ids) {
    for (int i = 0; i < n; i++)
        if (ids[i] && g_buf[ids[i]]) {
            MglBuffer *b = g_buf[ids[i]];
            Mgl_GiveBuffer(b->buf, b->used);
            g_buf[ids[i]] = nil;
            if (mgl.array == ids[i])
                mgl.array = 0;
            if (mgl.unpack == ids[i])
                mgl.unpack = 0;
            if (mgl.copyRead == ids[i])
                mgl.copyRead = 0;
        }
}
void glDeleteVertexArrays(GLsizei n, GLuint const *ids) {
    for (int i = 0; i < n; i++)
        if (ids[i]) {
            g_vao[ids[i]] = nil;
            if (mgl.vao == ids[i])
                mgl.vao = 0;
        }
}
static MglBuffer *Mgl_Bound(GLenum target) { return g_buf[*Mgl_BufferBinding(target)]; }
void glBufferData(GLenum target, GLsizeiptr size, void const *data, GLenum usage) {
    MglBuffer *b = Mgl_Bound(target);
    (void)usage;
    if (!b)
        return;
    if (!b->buf || Mgl_Busy(b->used) || b->buf.length < size ||
        (b->buf.length > 65536 && b->buf.length > (size_t)size * 4)) {
        Mgl_GiveBuffer(b->buf, b->used);
        b->buf = Mgl_TakeBuffer(MAX(size, 1));
        b->used = 0;
    }
    b->size = size;
    if (data && size)
        memcpy(b->buf.contents, data, size);
}
/* The caller writes part of a buffer an earlier draw may still read: it gets a copy, as GL's rules promise. */
static uint8_t *Mgl_Writable(MglBuffer *b, bool keep) {
    if (Mgl_Busy(b->used)) {
        id<MTLBuffer> n = Mgl_TakeBuffer(MAX(b->size, 1));
        if (keep)
            memcpy(n.contents, b->buf.contents, b->size);
        Mgl_GiveBuffer(b->buf, b->used);
        b->buf = n;
        b->used = 0;
    }
    return b->buf.contents;
}
void glBufferSubData(GLenum target, GLintptr ofs, GLsizeiptr size, void const *data) {
    MglBuffer *b = Mgl_Bound(target);
    if (b && b->buf && size && ofs + size <= b->size)
        memcpy(Mgl_Writable(b, true) + ofs, data, size);
}
void *glMapBufferRange(GLenum target, GLintptr ofs, GLsizeiptr size, GLbitfield flags) {
    MglBuffer *b = Mgl_Bound(target);
    if (!b || !b->buf || ofs + size > b->size)
        return NULL;
    return (flags & GL_MAP_UNSYNCHRONIZED_BIT ? (uint8_t *)b->buf.contents
                                              : Mgl_Writable(b, !(flags & GL_MAP_INVALIDATE_BUFFER_BIT))) +
           ofs;
}
void *glMapBuffer(GLenum target, GLenum access) {
    MglBuffer *b = Mgl_Bound(target);
    (void)access;
    return b && b->buf ? Mgl_Writable(b, true) : NULL;
}
GLboolean glUnmapBuffer(GLenum target) {
    (void)target;
    return GL_TRUE;
}
void glCopyBufferSubData(GLenum from, GLenum to, GLintptr a, GLintptr z, GLsizeiptr n) {
    MglBuffer *s = Mgl_Bound(from), *d = Mgl_Bound(to);
    if (s && d && s->buf && d->buf && n > 0) {
        uint8_t *w = Mgl_Writable(d, true);
        memmove(w + z, (uint8_t *)s->buf.contents + a, n);
    }
}
void glEnableVertexAttribArray(GLuint i) {
    MglArray *v = g_vao[mgl.vao];
    if (v && i < MGL_ATTRIBS)
        v->attr[i].on = true, v->dirty = true;
}
void glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, void const *ofs) {
    MglArray *v = g_vao[mgl.vao];
    if (!v || i >= MGL_ATTRIBS)
        return;
    mglAttrib_t *a = &v->attr[i];
    a->size = size;
    a->type = type;
    a->norm = norm;
    a->stride = stride;
    a->ofs = (int)(size_t)ofs;
    a->buffer = mgl.array;
    v->dirty = true;
}
