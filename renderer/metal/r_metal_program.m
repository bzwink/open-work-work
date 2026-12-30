/* GL shader and program objects, and their uniforms. */
#include "r_metal.h"

GLuint glCreateShader(GLenum type) {
    for (GLuint i = 1; i < 1024; i++)
        if (!g_shader[i]) {
            g_shader[i] = [MglShader new];
            g_shader[i]->vertex = type == GL_VERTEX_SHADER;
            return i;
        }
    return 0;
}
void glDeleteShader(GLuint id) {
    if (id)
        g_shader[id] = nil;
}
void glShaderSource(GLuint id, GLsizei n, GLchar const *const *s, GLint const *len) {
    NSMutableString *o = [NSMutableString new];
    for (int i = 0; i < n; i++) {
        if (len && len[i] >= 0)
            [o appendString:[[NSString alloc] initWithBytes:s[i] length:len[i] encoding:NSUTF8StringEncoding]];
        else
            [o appendString:@(s[i])];
    }
    g_shader[id]->source = o;
}
void glCompileShader(GLuint id) { (void)id; }
void glGetShaderiv(GLuint id, GLenum name, GLint *v) {
    (void)id;
    *v = name == GL_COMPILE_STATUS;
}
void glGetShaderInfoLog(GLuint id, GLsizei n, GLsizei *len, GLchar *out) {
    (void)id;
    if (n > 0)
        out[0] = 0;
    if (len)
        *len = 0;
}
GLuint glCreateProgram(void) {
    for (GLuint i = 1; i < 1024; i++)
        if (!g_prog[i]) {
            g_prog[i] = [MglProgram new];
            g_prog[i]->attribs = [NSMutableDictionary new];
            return i;
        }
    return 0;
}
void glDeleteProgram(GLuint id) {
    if (id) {
        g_prog[id] = nil;
        if (mgl.prog == id)
            mgl.prog = 0;
        mgl.eProg = nil;
    }
}
void glAttachShader(GLuint p, GLuint s) {
    if (g_shader[s]->vertex)
        g_prog[p]->vs = g_shader[s];
    else
        g_prog[p]->fs = g_shader[s];
}
void glBindAttribLocation(GLuint p, GLuint i, GLchar const *name) { g_prog[p]->attribs[@(name)] = @(i); }
void glLinkProgram(GLuint id) {
    @autoreleasepool {
        MglProgram *p = g_prog[id];
        if (!p->vs || !p->fs) {
            p->log = @"a stage is missing";
            return;
        }
        Mgl_Translate(p);
        p->vs = p->fs = nil;
    }
}
void glGetProgramiv(GLuint id, GLenum name, GLint *v) {
    MglProgram *p = g_prog[id];
    *v = name == GL_LINK_STATUS       ? p->vf && p->ff
         : name == GL_INFO_LOG_LENGTH ? (GLint)[p->log lengthOfBytesUsingEncoding:NSUTF8StringEncoding] + 1
                                      : 0;
}
void glGetProgramInfoLog(GLuint id, GLsizei n, GLsizei *len, GLchar *out) {
    strlcpy(out, g_prog[id]->log ? g_prog[id]->log.UTF8String : "", n);
    if (len)
        *len = (GLsizei)strlen(out);
}
void glUseProgram(GLuint id) { mgl.prog = id; }
void glDetachShader(GLuint p, GLuint s) {
    (void)p;
    (void)s;
}
GLint glGetAttribLocation(GLuint id, GLchar const *name) {
    NSNumber *n = g_prog[id]->attribs[@(name)];
    return n ? n.intValue : -1;
}
GLint glGetUniformLocation(GLuint id, GLchar const *name) {
    MglProgram *p = g_prog[id];
    size_t n = strcspn(name, "[");
    for (int i = 0; i < p->numUni; i++)
        if (strlen(p->uni[i].name) == n && !strncmp(p->uni[i].name, name, n))
            return i;
    return -1;
}
static void Mgl_Uniform(GLint loc, GLsizei count, void const *data, size_t bytes) {
    MglProgram *p = g_prog[mgl.prog];
    if (!p || loc < 0 || loc >= p->numUni)
        return;
    mglUniform_t *u = &p->uni[loc];
    count = MIN(count, u->count);
    if (u->samplerIndex >= 0) {
        for (int i = 0; i < count; i++)
            p->samp[u->samplerIndex + i].unit = ((GLint const *)data)[i];
        return;
    }
    uint8_t *d = u->big ? p->big : p->block + u->ofs;
    if (u->type == GL_FLOAT_MAT3)
        for (int i = 0; i < count * 3; i++)
            memcpy(d + i * 16, (float const *)data + i * 3, 12);
    else
        for (int i = 0; i < count; i++)
            memcpy(d + (size_t)i * u->stride, (uint8_t const *)data + i * bytes, bytes);
    if (u->big) {
        p->bigDirty = true;
        p->bigUsed = MAX(p->bigUsed, count * u->stride);
    } else
        p->blockDirty = true;
}
void glUniform1fv(GLint l, GLsizei n, GLfloat const *v) { Mgl_Uniform(l, n, v, 4); }
void glUniform1f(GLint l, GLfloat v) { Mgl_Uniform(l, 1, &v, 4); }
void glUniform1i(GLint l, GLint v) { Mgl_Uniform(l, 1, &v, 4); }
void glUniform2fv(GLint l, GLsizei n, GLfloat const *v) { Mgl_Uniform(l, n, v, 8); }
void glUniform3fv(GLint l, GLsizei n, GLfloat const *v) { Mgl_Uniform(l, n, v, 12); }
void glUniform4fv(GLint l, GLsizei n, GLfloat const *v) { Mgl_Uniform(l, n, v, 16); }
void glUniform1iv(GLint l, GLsizei n, GLint const *v) { Mgl_Uniform(l, n, v, 4); }
void glUniform2iv(GLint l, GLsizei n, GLint const *v) { Mgl_Uniform(l, n, v, 8); }
void glUniformMatrix3fv(GLint l, GLsizei n, GLboolean t, GLfloat const *v) {
    if (t)
        Mgl_Once("transposed uniform", 3);
    Mgl_Uniform(l, n, v, 36);
}
void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean t, GLfloat const *v) {
    if (t)
        Mgl_Once("transposed uniform", 4);
    Mgl_Uniform(l, n, v, 64);
}
