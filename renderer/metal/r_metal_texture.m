/* GL textures, framebuffers and pixel reads. */
#include "r_metal.h"

void glActiveTexture(GLenum unit) { mgl.unit = (unit - GL_TEXTURE0) & (MGL_UNITS - 1); }
void glBindTexture(GLenum target, GLuint id) {
    if (target != GL_TEXTURE_2D)
        Mgl_Once("texture target", target);
    mgl.units[mgl.unit] = id;
}
void glDeleteTextures(GLsizei n, GLuint const *ids) {
    for (int i = 0; i < n; i++)
        if (ids[i] && g_tex[ids[i]]) {
            MglTexture *t = g_tex[ids[i]];
            Mgl_GiveBuffer(t->texels, t->used);
            g_tex[ids[i]] = nil;
            for (int u = 0; u < MGL_UNITS; u++)
                if (mgl.units[u] == ids[i])
                    mgl.units[u] = 0;
        }
}
static MglTexture *Mgl_Tex(void) { return mgl.units[mgl.unit] ? g_tex[mgl.units[mgl.unit]] : nil; }
void glTexParameteri(GLenum target, GLenum name, GLint v) {
    MglTexture *t = Mgl_Tex();
    (void)target;
    if (!t)
        return;
    t->sampler = nil;
    switch (name) {
        case GL_TEXTURE_MIN_FILTER: t->minf = v; break;
        case GL_TEXTURE_MAG_FILTER: t->magf = v; break;
        case GL_TEXTURE_WRAP_S: t->wrapS = v; break;
        case GL_TEXTURE_WRAP_T: t->wrapT = v; break;
        case GL_TEXTURE_MAX_LEVEL: t->maxLevel = v; break;
        case GL_TEXTURE_BASE_LEVEL:
            if (v)
                Mgl_Once("base level", v);
            break;
        case GL_TEXTURE_COMPARE_MODE:
            if (v != GL_NONE)
                Mgl_Once("depth compare", v);
            break;
        case GL_TEXTURE_MAX_ANISOTROPY_EXT: t->aniso = v; break;
        default: Mgl_Once("texture parameter", name);
    }
}
void glTexParameterf(GLenum target, GLenum name, GLfloat v) {
    if (name == GL_TEXTURE_MAX_ANISOTROPY_EXT) {
        MglTexture *t = Mgl_Tex();
        if (t)
            t->aniso = v, t->sampler = nil;
    } else
        glTexParameteri(target, name, (GLint)v);
}
void glPixelStorei(GLenum name, GLint v) {
    if (name == GL_UNPACK_ALIGNMENT)
        mgl.unpackAlign = v;
    else if (name == GL_PACK_ALIGNMENT)
        mgl.packAlign = v;
    else
        Mgl_Once("pixel store", name);
}
static int Mgl_FullLevels(int w, int h) {
    int n = 1;
    while (MAX(w, h) >> n)
        n++;
    return n;
}
static bool Mgl_InThisBuffer(MglTexture *t) { return mgl.cb && t->used == mgl.serial; }
/* Rows of blocks into one level: straight in when the GPU is done with the texture, else as a GPU copy in order. */
static void Mgl_Put(
    MglTexture *t, int level, int x, int y, int w, int h, uint8_t const *data, size_t pitch, size_t bytes) {
    MTLRegion const r = MTLRegionMake2D(x, y, w, h);
    if (!Mgl_Busy(t->used) && t->tex.storageMode == MTLStorageModeShared) {
        [t->tex replaceRegion:r mipmapLevel:level withBytes:data bytesPerRow:pitch];
        return;
    }
    bool const inside = Mgl_InThisBuffer(t);
    id<MTLBuffer> s = Mgl_TakeBuffer(bytes);
    memcpy(s.contents, data, bytes);
    id<MTLBlitCommandEncoder> b;
    @autoreleasepool {
        if (inside) {
            Mgl_EndPass(false);
            b = [mgl.cb blitCommandEncoder];
        } else
            b = Mgl_UploadBlit();
        [b copyFromBuffer:s sourceOffset:0 sourceBytesPerRow:pitch sourceBytesPerImage:bytes
                     sourceSize:MTLSizeMake(w, h, 1)
                      toTexture:t->tex
               destinationSlice:0
               destinationLevel:level
              destinationOrigin:MTLOriginMake(x, y, 0)];
        if (inside)
            [b endEncoding];
    }
    t->used = mgl.serial;
    Mgl_GiveBuffer(s, mgl.serial);
}
static uint8_t const *Mgl_Source(void const *data) {
    if (!mgl.unpack)
        return data;
    MglBuffer *b = g_buf[mgl.unpack];
    return b && b->buf ? (uint8_t const *)b->buf.contents + (size_t)data : NULL;
}
static bool Mgl_Is4(MTLPixelFormat f) { return f == MTLPixelFormatRGBA8Unorm || f == MTLPixelFormatBGRA8Unorm; }
static void Mgl_PutPixels(
    MglTexture *t, int level, int x, int y, int w, int h, GLenum format, GLenum type, uint8_t const *src) {
    MTLPixelFormat const f = t->tex.pixelFormat;
    if (f == MTLPixelFormatR8Unorm && format == GL_RED && type == GL_UNSIGNED_BYTE) {
        size_t const p = (w + mgl.unpackAlign - 1) / mgl.unpackAlign * mgl.unpackAlign;
        Mgl_Put(t, level, x, y, w, h, src, p, p * h);
        return;
    }
    if (!Mgl_Is4(f) || type != GL_UNSIGNED_BYTE) {
        Mgl_Once("pixel upload", format << 16 | type);
        return;
    }
    bool const rgba = format == GL_RGBA, bgra = format == GL_BGRA, want = f == MTLPixelFormatBGRA8Unorm;
    if ((rgba && !want) || (bgra && want)) {
        Mgl_Put(t, level, x, y, w, h, src, (size_t)w * 4, (size_t)w * 4 * h);
        return;
    }
    if (!rgba && !bgra && format != GL_RGB && format != GL_BGR) {
        Mgl_Once("pixel format", format);
        return;
    }
    int const n = rgba || bgra ? 4 : 3;
    size_t const p = ((size_t)w * n + mgl.unpackAlign - 1) / mgl.unpackAlign * mgl.unpackAlign;
    bool const swap = (bgra || format == GL_BGR) != want;
    uint8_t *tmp = malloc((size_t)w * h * 4);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            uint8_t const *a = src + j * p + i * n;
            uint8_t *d = tmp + ((size_t)j * w + i) * 4;
            d[0] = a[swap ? 2 : 0];
            d[1] = a[1];
            d[2] = a[swap ? 0 : 2];
            d[3] = n == 4 ? a[3] : 255;
        }
    Mgl_Put(t, level, x, y, w, h, tmp, (size_t)w * 4, (size_t)w * 4 * h);
    free(tmp);
}
/* Gives the texture storage for a level, keeping what it has; false when the level does not belong to the picture. */
static bool Mgl_Storage(MglTexture *t, int level, MTLPixelFormat f, int w, int h, bool target, bool opaque) {
    if (!level) {
        int const levels = target || w * h <= 1 ? 1 : Mgl_FullLevels(w, h);
        if (!t->tex || t->tex.pixelFormat != f || t->width != w || t->height != h || Mgl_Busy(t->used) ||
            t->opaque != opaque || (target && !(t->tex.usage & MTLTextureUsageRenderTarget))) {
            t->tex = Mgl_NewTexture(f, w, h, levels, target, opaque);
            t->levels = levels;
            t->used = 0;
        }
        t->width = w;
        t->height = h;
        t->defined = 1;
        t->opaque = opaque;
        t->sampler = nil;
        return t->tex != nil;
    }
    if (!t->tex || t->tex.pixelFormat != f || w != MAX(t->width >> level, 1) || h != MAX(t->height >> level, 1)) {
        if (!t->tex || !Mgl_Is4(f) || !Mgl_Is4(t->tex.pixelFormat)) {
            Mgl_Once("mip level", level);
            return false;
        }
        if (w != MAX(t->width >> level, 1) || h != MAX(t->height >> level, 1))
            return false;
    }
    if (level >= t->levels) {
        int const n = Mgl_FullLevels(t->width, t->height);
        if (level >= n)
            return false;
        id<MTLTexture> x = Mgl_NewTexture(t->tex.pixelFormat, t->width, t->height, n, false, t->opaque);
        Mgl_CopyTexture(t->tex, x, t->levels);
        t->tex = x;
        t->levels = n;
        t->used = mgl.serial;
    }
    if (level == t->defined)
        t->defined++;
    t->sampler = nil;
    return true;
}
void glTexImage2D(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format,
    GLenum type, void const *data) {
    MglTexture *t = Mgl_Tex();
    (void)target;
    (void)border;
    if (!t || w <= 0 || h <= 0)
        return;
    uint8_t const *src = data || mgl.unpack ? Mgl_Source(data) : NULL;
    if (internal == GL_RGBA32F) {
        Mgl_GiveBuffer(t->texels, t->used);
        t->texels = Mgl_TakeBuffer((size_t)w * h * 16);
        t->width = w;
        t->height = h;
        t->used = t->texelSerial = 0;
        t->texelLo = t->texelHi = 0;
        if (w != 1024)
            Mgl_Once("float texture width", w);
        if (src)
            memcpy(t->texels.contents, src, (size_t)w * h * 16);
        return;
    }
    MTLPixelFormat f;
    bool opaque = false;
    switch (internal) {
        case GL_RGBA:
        case GL_RGBA8: f = format == GL_BGRA ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatRGBA8Unorm; break;
        case GL_RGB:
        case GL_RGB8:
            f = MTLPixelFormatRGBA8Unorm;
            opaque = true;
            break;
        case GL_R8:
        case GL_RED: f = MTLPixelFormatR8Unorm; break;
        case GL_RGBA16F: f = MTLPixelFormatRGBA16Float; break;
        case GL_RGB10_A2: f = MTLPixelFormatRGB10A2Unorm; break;
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_COMPONENT16:
        case GL_DEPTH_COMPONENT24:
        case GL_DEPTH_COMPONENT32F: f = MTLPixelFormatDepth32Float; break;
        default: Mgl_Once("texture format", internal); return;
    }
    if (!Mgl_Storage(t, level, f, w, h, !src, opaque && src))
        return;
    if (src)
        Mgl_PutPixels(t, level, 0, 0, w, h, format, type, src);
}
void glTexSubImage2D(
    GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void const *data) {
    MglTexture *t = Mgl_Tex();
    (void)target;
    uint8_t const *src = Mgl_Source(data);
    if (!t || !src || w <= 0 || h <= 0)
        return;
    if (!t->texels) {
        if (t->tex)
            Mgl_PutPixels(t, level, x, y, w, h, format, type, src);
        return;
    }
    size_t const row = (size_t)t->width * 16;
    uint8_t *d = t->texels.contents;
    if (x || w != t->width) {
        Mgl_Once("float texture part", w);
        return;
    }
    /* Draws of this frame read rows written before: new rows go in place, rows they read must not change under them. */
    bool replace = false;
    if (Mgl_Busy(t->used)) {
        if (t->texelSerial != mgl.serial || !mgl.cb)
            replace = true;
        else if (y < t->texelHi && y + h > t->texelLo) {
            int const a = MAX(y, t->texelLo), z = MIN(y + h, t->texelHi);
            replace = memcmp(d + a * row, src + (a - y) * row, (z - a) * row) != 0;
        }
    }
    if (replace) {
        id<MTLBuffer> n = Mgl_TakeBuffer(row * t->height);
        bool const same = t->texelSerial == mgl.serial && mgl.cb;
        if (same)
            memcpy((uint8_t *)n.contents + t->texelLo * row, d + t->texelLo * row, (t->texelHi - t->texelLo) * row);
        else
            t->texelLo = y, t->texelHi = y;
        Mgl_GiveBuffer(t->texels, t->used);
        t->texels = n;
        t->used = 0;
        d = n.contents;
    } else if (!Mgl_Busy(t->used))
        t->texelLo = y, t->texelHi = y;
    memcpy(d + y * row, src, h * row);
    t->texelLo = MIN(t->texelLo, y);
    t->texelHi = MAX(t->texelHi, y + h);
}
void glCompressedTexImage2D(
    GLenum target, GLint level, GLenum internal, GLsizei w, GLsizei h, GLint border, GLsizei size, void const *data) {
    MglTexture *t = Mgl_Tex();
    (void)target;
    (void)border;
    if (!t || !data)
        return;
    MTLPixelFormat f;
    int block = 16;
    bool opaque = false;
    switch (internal) {
        case GL_COMPRESSED_RGB_S3TC_DXT1_EXT: opaque = true; /* fallthrough */
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
            f = MTLPixelFormatBC1_RGBA;
            block = 8;
            break;
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT: f = MTLPixelFormatBC2_RGBA; break;
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: f = MTLPixelFormatBC3_RGBA; break;
        case GL_COMPRESSED_RG_RGTC2: f = MTLPixelFormatBC5_RGUnorm; break;
        default: Mgl_Once("compressed format", internal); return;
    }
    if (Mgl_Storage(t, level, f, w, h, false, opaque))
        Mgl_Put(t, level, 0, 0, w, h, data, (size_t)(w + 3) / 4 * block, size);
}
void glGenerateMipmap(GLenum target) {
    MglTexture *t = Mgl_Tex();
    (void)target;
    if (!t || !t->tex)
        return;
    int const n = Mgl_FullLevels(t->width, t->height);
    if (t->levels < n) {
        id<MTLTexture> x = Mgl_NewTexture(t->tex.pixelFormat, t->width, t->height, n, false, t->opaque);
        Mgl_CopyTexture(t->tex, x, 1);
        t->tex = x;
        t->levels = n;
        t->used = mgl.serial;
    }
    if (n > 1)
        @autoreleasepool {
            if (Mgl_InThisBuffer(t)) {
                Mgl_EndPass(false);
                id<MTLBlitCommandEncoder> b = [mgl.cb blitCommandEncoder];
                [b generateMipmapsForTexture:t->tex];
                [b endEncoding];
            } else
                [Mgl_UploadBlit() generateMipmapsForTexture:t->tex];
            t->used = mgl.serial;
        }
    t->defined = n;
    t->sampler = nil;
}

void glBindFramebuffer(GLenum target, GLuint id) {
    if (target != GL_READ_FRAMEBUFFER)
        mgl.drawFbo = id;
    if (target != GL_DRAW_FRAMEBUFFER)
        mgl.readFbo = id;
}
void glDeleteFramebuffers(GLsizei n, GLuint const *ids) {
    for (int i = 0; i < n; i++)
        if (ids[i]) {
            g_fbo[ids[i]] = nil;
            if (mgl.drawFbo == ids[i])
                mgl.drawFbo = 0;
            if (mgl.readFbo == ids[i])
                mgl.readFbo = 0;
        }
}
void glFramebufferTexture2D(GLenum target, GLenum at, GLenum tt, GLuint tex, GLint level) {
    MglFramebuffer *f = g_fbo[target == GL_READ_FRAMEBUFFER ? mgl.readFbo : mgl.drawFbo];
    (void)tt;
    (void)level;
    if (!f)
        return;
    if (at == GL_DEPTH_ATTACHMENT)
        f->depth = g_tex[tex];
    else
        f->color = tex ? g_tex[tex] : nil;
}
GLenum glCheckFramebufferStatus(GLenum target) {
    GLuint const id = target == GL_READ_FRAMEBUFFER ? mgl.readFbo : mgl.drawFbo;
    MglFramebuffer *f = g_fbo[id];
    return !id || (f && ((f->color && f->color->tex &&
                             !(f->color->tex.pixelFormat >= MTLPixelFormatBC1_RGBA &&
                                 f->color->tex.pixelFormat <= MTLPixelFormatBC5_RGSnorm)) ||
                            (!f->color && f->depth && f->depth->tex)))
               ? GL_FRAMEBUFFER_COMPLETE
               : GL_FRAMEBUFFER_UNSUPPORTED;
}
void glBindRenderbuffer(GLenum target, GLuint id) {
    (void)target;
    mgl.rbo = id;
}
void glDeleteRenderbuffers(GLsizei n, GLuint const *ids) {
    for (int i = 0; i < n; i++)
        if (ids[i])
            g_rb[ids[i]] = nil;
}
void glRenderbufferStorage(GLenum target, GLenum internal, GLsizei w, GLsizei h) {
    MglTexture *t = g_rb[mgl.rbo];
    (void)target;
    if (!t)
        return;
    bool const depth = internal == GL_DEPTH_COMPONENT24 || internal == GL_DEPTH_COMPONENT16 ||
                       internal == GL_DEPTH_COMPONENT;
    if (!depth && internal != GL_RGBA8)
        Mgl_Once("renderbuffer format", internal);
    t->tex = Mgl_NewTexture(depth ? MTLPixelFormatDepth32Float : MTLPixelFormatRGBA8Unorm, w, h, 1, true, false);
    t->width = w;
    t->height = h;
}
void glFramebufferRenderbuffer(GLenum target, GLenum at, GLenum rt, GLuint id) {
    MglFramebuffer *f = g_fbo[target == GL_READ_FRAMEBUFFER ? mgl.readFbo : mgl.drawFbo];
    (void)rt;
    if (!f)
        return;
    if (at == GL_DEPTH_ATTACHMENT)
        f->depth = id ? g_rb[id] : nil;
    else
        f->color = id ? g_rb[id] : nil;
}
void glDrawBuffers(GLsizei n, GLenum const *b) {
    (void)n;
    (void)b;
}
void glReadBuffer(GLenum b) { (void)b; }
/* One stored texel as four floats. */
static void Mgl_Texel(MTLPixelFormat f, uint8_t const *a, float *out) {
    uint32_t v;
    memcpy(&v, a, sizeof(v));
    switch (f) {
        case MTLPixelFormatRGB10A2Unorm:
            for (int i = 0; i < 3; i++)
                out[i] = (v >> i * 10 & 1023) / 1023.0f;
            out[3] = (v >> 30) / 3.0f;
            break;
        case MTLPixelFormatRGBA16Float:
            for (int i = 0; i < 4; i++)
                out[i] = ((__fp16 const *)a)[i];
            break;
        case MTLPixelFormatDepth32Float: memcpy(out, a, sizeof(*out)); break;
        default:
            for (int i = 0; i < 4; i++)
                out[i] = a[f == MTLPixelFormatBGRA8Unorm && i < 3 ? 2 - i : i] / 255.0f;
    }
}
/* Waits for the GPU: screenshots and tests only. */
void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *out) {
    id<MTLTexture> color, depth;
    Mgl_Targets(mgl.readFbo, &color, &depth);
    bool const z = format == GL_DEPTH_COMPONENT, window = !mgl.readFbo;
    id<MTLTexture> const from = z ? depth : color;
    MTLPixelFormat const f = from.pixelFormat;
    if (!from || (z && type != GL_FLOAT) || (!z && format != GL_RGBA) || (type != GL_FLOAT && type != GL_UNSIGNED_BYTE) ||
        (!z && !Mgl_Is4(f) && f != MTLPixelFormatRGB10A2Unorm && f != MTLPixelFormatRGBA16Float)) {
        Mgl_Once("read pixels", format);
        return;
    }
    int const W = (int)from.width, H = (int)from.height;
    if (x < 0 || y < 0 || x + w > W || y + h > H) {
        Mgl_Once("read pixels size", w);
        return;
    }
    size_t const texel = f == MTLPixelFormatRGBA16Float ? 8 : 4, pitch = (w * texel + 255) & ~(size_t)255;
    id<MTLBuffer> b = Mgl_TakeBuffer(pitch * h);
    Mgl_NeedCommands();
    Mgl_EndPass(false);
    @autoreleasepool {
        id<MTLBlitCommandEncoder> e = [mgl.cb blitCommandEncoder];
        [e copyFromTexture:from
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(x, window ? H - y - h : y, 0)
                          sourceSize:MTLSizeMake(w, h, 1)
                            toBuffer:b
                   destinationOffset:0
              destinationBytesPerRow:pitch
            destinationBytesPerImage:pitch * h];
        [e endEncoding];
    }
    uint64_t const serial = mgl.serial;
    Mgl_Commit(true);
    int const n = z ? 1 : 4;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float v[4];
            size_t const at = ((size_t)j * w + i) * n;
            Mgl_Texel(f, (uint8_t *)b.contents + (window ? h - 1 - j : j) * pitch + i * texel, v);
            for (int k = 0; k < n; k++)
                if (type == GL_FLOAT)
                    ((float *)out)[at + k] = v[k];
                else
                    ((uint8_t *)out)[at + k] = (uint8_t)(MAX(0.0f, MIN(v[k], 1.0f)) * 255 + 0.5f);
        }
    Mgl_GiveBuffer(b, serial);
}
void glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1,
    GLbitfield mask, GLenum filter) {
    if (!(mask & GL_COLOR_BUFFER_BIT)) {
        Mgl_Once("blit mask", mask);
        return;
    }
    id<MTLTexture> from, x;
    Mgl_Targets(mgl.readFbo, &from, &x);
    if (!from)
        return;
    if (!Mgl_PassIsCurrent())
        Mgl_OpenPass(false, false);
    if (from == mgl.encColor) {
        Mgl_Once("blit onto itself", 0);
        return;
    }
    MTLScissorRect sc;
    if (!Mgl_Scissor(&sc))
        return;
    if (mgl.readFbo)
        g_fbo[mgl.readFbo]->color->used = mgl.serial;
    float const W = from.width, H = from.height;
    float v0 = sy0 / H, v1 = sy1 / H;
    if (!mgl.readFbo)
        v0 = 1 - v0, v1 = 1 - v1;
    /* The quad's first row is the target's row 0: the window's top, a framebuffer texture's GL bottom. */
    float const r[4] = { sx0 / W, mgl.flip ? v0 : v1, sx1 / W, mgl.flip ? v1 : v0 };
    @autoreleasepool {
        [mgl.enc setRenderPipelineState:Mgl_UtilPipe(@"copy", mgl.encColor.pixelFormat,
                                            mgl.encDepth ? mgl.encDepth.pixelFormat : 0, 15)];
        [mgl.enc setDepthStencilState:Mgl_Depth(MTLCompareFunctionAlways, false)];
        [mgl.enc setCullMode:MTLCullModeNone];
        [mgl.enc setDepthBias:0 slopeScale:0 clamp:0];
        [mgl.enc setViewport:(MTLViewport){ dx0, mgl.flip ? dy0 : mgl.targetH - dy1, dx1 - dx0, dy1 - dy0, 0, 1 }];
        [mgl.enc setScissorRect:sc];
        static id<MTLSamplerState> ss[2];
        int const k = filter == GL_LINEAR;
        if (!ss[k]) {
            MTLSamplerDescriptor *d = [MTLSamplerDescriptor new];
            d.minFilter = d.magFilter = k ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
            ss[k] = [mgl.dev newSamplerStateWithDescriptor:d];
        }
        [mgl.enc setVertexBytes:r length:16 atIndex:0];
        [mgl.enc setFragmentTexture:from atIndex:0];
        [mgl.enc setFragmentSamplerState:ss[k] atIndex:0];
        [mgl.enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    mgl.ePipe = mgl.eDepth = NULL;
    mgl.eTexF[0] = mgl.eSampF[0] = NULL;
    mgl.eCull = mgl.ePoly = -1;
    mgl.eVp.width = -1;
    mgl.eSc.width = (NSUInteger)-1;
}
