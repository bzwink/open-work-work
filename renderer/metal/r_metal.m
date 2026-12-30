/* Command buffers, render passes and the buffers handed back once the GPU has finished with them. */
#include "r_metal.h"

@implementation MglBuffer
@end
@implementation MglTexture
@end
@implementation MglFramebuffer
@end
@implementation MglArray
@end
@implementation MglShader
@end
@implementation MglProgram
- (void)dealloc {
    for (int i = 0; i < numPipes; i++)
        CFRelease(pipes[i].pipe);
    free(pipes);
    free(block);
    free(big);
}
@end

MglBuffer *__strong g_buf[MGL_IDS];
MglTexture *__strong g_tex[MGL_IDS];
MglTexture *__strong g_rb[4096];
MglFramebuffer *__strong g_fbo[4096];
MglArray *__strong g_vao[MGL_IDS];
MglShader *__strong g_shader[1024];
MglProgram *__strong g_prog[1024];
mglState_t mgl;
_Atomic uint64_t g_gpuNs[64]; /* GPU time by command buffer serial, modulo 64 */
_Atomic uint64_t g_gpuSerial[64];

void Mgl_Once(char const *what, long value) {
    static struct {
        char const *what;
        long value;
    } seen[128];
    static int count;
    for (int i = 0; i < count; i++)
        if (seen[i].what == what && seen[i].value == value)
            return;
    if (count < 128)
        seen[count].what = what, seen[count++].value = value;
    fprintf(stderr, "Metal: not handled: %s (0x%lx)\n", what, value);
}

typedef struct {
    void *buf;
    uint64_t serial;
} mglFree_t;
static struct {
    mglFree_t *item;
    int head, count, cap;
} g_pool[40];
static int Mgl_Class(size_t n) {
    int c = 8;
    while (((size_t)1 << c) < n)
        c++;
    return c;
}
id<MTLBuffer> Mgl_TakeBuffer(size_t n) {
    int const c = Mgl_Class(n);
    typeof(g_pool[0]) *p = g_pool + c;
    if (p->count && p->item[p->head].serial <= atomic_load(&mgl.done)) {
        void *b = p->item[p->head].buf;
        p->head = (p->head + 1) % p->cap;
        p->count--;
        return (__bridge_transfer id<MTLBuffer>)b;
    }
    return [mgl.dev newBufferWithLength:(size_t)1 << c options:MTLResourceStorageModeShared];
}
void Mgl_GiveBuffer(id<MTLBuffer> buf, uint64_t serial) {
    if (!buf || buf.length > (32u << 20))
        return;
    typeof(g_pool[0]) *p = g_pool + Mgl_Class(buf.length);
    if (p->count == p->cap) {
        int const cap = p->cap ? p->cap * 2 : 16;
        mglFree_t *n = malloc(cap * sizeof(*n));
        for (int i = 0; i < p->count; i++)
            n[i] = p->item[(p->head + i) % p->cap];
        free(p->item);
        p->item = n;
        p->cap = cap;
        p->head = 0;
    }
    p->item[(p->head + p->count++) % p->cap] = (mglFree_t){ (__bridge_retained void *)buf, serial };
}
bool Mgl_Busy(uint64_t used) { return used > atomic_load(&mgl.done); }

void Mgl_NeedCommands(void) {
    if (mgl.cb)
        return;
    @autoreleasepool {
        mgl.cb = [mgl.queue commandBuffer];
    }
    mgl.serial++;
    mgl.chunks = [NSMutableArray new];
    mgl.chunk = nil;
}
id<MTLBlitCommandEncoder> Mgl_UploadBlit(void) {
    Mgl_NeedCommands();
    if (!mgl.up)
        @autoreleasepool {
            mgl.up = [mgl.queue commandBuffer];
            mgl.upblit = [mgl.up blitCommandEncoder];
        }
    return mgl.upblit;
}
void Mgl_EndPass(bool discardDepth) {
    if (!mgl.enc)
        return;
    if (mgl.encColor)
        [mgl.enc setColorStoreAction:MTLStoreActionStore atIndex:0];
    if (mgl.encDepth)
        [mgl.enc setDepthStoreAction:discardDepth ? MTLStoreActionDontCare : MTLStoreActionStore];
    [mgl.enc endEncoding];
    mgl.enc = nil;
    mgl.encColor = mgl.encDepth = nil;
}
void Mgl_Commit(bool wait) {
    if (!mgl.cb)
        return;
    Mgl_EndPass(false);
    if (mgl.up) {
        [mgl.upblit endEncoding];
        [mgl.up commit];
        mgl.up = nil;
        mgl.upblit = nil;
    }
    uint64_t const serial = mgl.serial;
    for (id<MTLBuffer> b in mgl.chunks)
        Mgl_GiveBuffer(b, serial);
    [mgl.cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
        if (c.error)
            fprintf(stderr, "Metal: %s\n", c.error.localizedDescription.UTF8String);
        atomic_store(&g_gpuNs[serial % 64], (uint64_t)((c.GPUEndTime - c.GPUStartTime) * 1e9));
        atomic_store(&g_gpuSerial[serial % 64], serial);
        atomic_store(&mgl.done, serial);
    }];
    [mgl.cb commit];
    if (wait) {
        [mgl.cb waitUntilCompleted];
        while (atomic_load(&mgl.done) < serial)
            usleep(20);
    }
    mgl.cb = nil;
    mgl.chunks = nil;
    mgl.chunk = nil;
}
void Mgl_Alloc(size_t n, id<MTLBuffer> *buf, size_t *ofs) {
    size_t at = (mgl.chunkUsed + 255) & ~(size_t)255;
    if (!mgl.chunk || at + n > mgl.chunk.length) {
        mgl.chunk = Mgl_TakeBuffer(n > MGL_CHUNK ? n : MGL_CHUNK);
        [mgl.chunks addObject:mgl.chunk];
        at = 0;
    }
    mgl.chunkUsed = at + n;
    *buf = mgl.chunk;
    *ofs = at;
}
void Mgl_Targets(GLuint fbo, id<MTLTexture> *color, id<MTLTexture> *depth) {
    if (!fbo) {
        *color = mgl.back;
        *depth = mgl.backDepth;
        return;
    }
    MglFramebuffer *f = g_fbo[fbo];
    *color = f->color ? f->color->tex : nil;
    *depth = f->depth ? f->depth->tex : nil;
}
id<MTLTexture> Mgl_NewTexture(MTLPixelFormat format, int w, int h, int levels, bool target, bool opaque) {
    @autoreleasepool {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h
                                                                                 mipmapped:NO];
        d.mipmapLevelCount = levels;
        d.usage = MTLTextureUsageShaderRead | (target ? MTLTextureUsageRenderTarget : 0);
        d.storageMode = target ? MTLStorageModePrivate : MTLStorageModeShared;
        if (opaque)
            d.swizzle = MTLTextureSwizzleChannelsMake(
                MTLTextureSwizzleRed, MTLTextureSwizzleGreen, MTLTextureSwizzleBlue, MTLTextureSwizzleOne);
        return [mgl.dev newTextureWithDescriptor:d];
    }
}
void Mgl_CopyTexture(id<MTLTexture> from, id<MTLTexture> to, int levels) {
    Mgl_NeedCommands();
    Mgl_EndPass(false);
    @autoreleasepool {
        id<MTLBlitCommandEncoder> b = [mgl.cb blitCommandEncoder];
        for (int l = 0; l < levels; l++)
            [b copyFromTexture:from sourceSlice:0 sourceLevel:l sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(MAX(from.width >> l, 1), MAX(from.height >> l, 1), 1)
                        toTexture:to
                 destinationSlice:0
                 destinationLevel:l
                destinationOrigin:MTLOriginMake(0, 0, 0)];
        [b endEncoding];
    }
}
/* A texture made for pictures from files is not a drawing target; the first framebuffer drawn to makes it one. */
void Mgl_MakeTarget(MglTexture *t) {
    if (!t || !t->tex || (t->tex.usage & MTLTextureUsageRenderTarget))
        return;
    id<MTLTexture> n = Mgl_NewTexture(t->tex.pixelFormat, t->width, t->height, t->levels, true, false);
    Mgl_CopyTexture(t->tex, n, t->levels);
    t->tex = n;
    t->used = mgl.serial;
}
void Mgl_NeedBack(void) {
    int w, h;
    SDL_GL_GetDrawableSize(mgl.window, &w, &h);
    if (mgl.back && mgl.back.width == w && mgl.back.height == h)
        return;
    w = MAX(w, 1), h = MAX(h, 1);
    mgl.back = Mgl_NewTexture(MTLPixelFormatBGRA8Unorm, w, h, 1, true, false);
    mgl.backDepth = Mgl_NewTexture(MTLPixelFormatDepth32Float, w, h, 1, true, false);
}
/* Opens a pass on the bound draw framebuffer; clears given here cost nothing. */
void Mgl_OpenPass(bool clearColor, bool clearDepth) {
    id<MTLTexture> color, depth;
    if (mgl.drawFbo) {
        Mgl_MakeTarget(g_fbo[mgl.drawFbo]->color);
    }
    Mgl_Targets(mgl.drawFbo, &color, &depth);
    Mgl_NeedCommands();
    Mgl_EndPass(false);
    if (mgl.drawFbo) {
        MglFramebuffer *f = g_fbo[mgl.drawFbo];
        if (f->color)
            f->color->used = mgl.serial;
        if (f->depth)
            f->depth->used = mgl.serial;
    }
    @autoreleasepool {
        MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
        if (color) {
            p.colorAttachments[0].texture = color;
            p.colorAttachments[0].storeAction = MTLStoreActionUnknown;
            p.colorAttachments[0].loadAction = clearColor ? MTLLoadActionClear : MTLLoadActionLoad;
            p.colorAttachments[0].clearColor = MTLClearColorMake(
                mgl.clear[0], mgl.clear[1], mgl.clear[2], mgl.clear[3]);
        }
        if (depth) {
            p.depthAttachment.texture = depth;
            p.depthAttachment.storeAction = MTLStoreActionUnknown;
            p.depthAttachment.loadAction = clearDepth ? MTLLoadActionClear : MTLLoadActionLoad;
            p.depthAttachment.clearDepth = 1;
        }
        mgl.enc = [mgl.cb renderCommandEncoderWithDescriptor:p];
    }
    mgl.encColor = color;
    mgl.encDepth = depth;
    /* Row 0 of a GL framebuffer texture is its bottom row, which later samples rely on; the window's is its top. */
    mgl.flip = mgl.drawFbo != 0;
    id<MTLTexture> any = color ? color : depth;
    mgl.targetW = (int)any.width;
    mgl.targetH = (int)any.height;
    mgl.ePipe = mgl.eDepth = NULL;
    memset(mgl.eTexV, 0, sizeof(mgl.eTexV));
    memset(mgl.eTexF, 0, sizeof(mgl.eTexF));
    memset(mgl.eSampF, 0, sizeof(mgl.eSampF));
    memset(mgl.eVb, 0, sizeof(mgl.eVb));
    mgl.eCull = mgl.ePoly = mgl.eWind = -1;
    mgl.eVp.width = -1;
    mgl.eSc.width = (NSUInteger)-1;
    mgl.eMiscLayout = mgl.eMiscFlip = -1;
    mgl.eProg = nil;
    mgl.fresh = true;
}
bool Mgl_PassIsCurrent(void) {
    id<MTLTexture> color, depth;
    if (!mgl.enc)
        return false;
    Mgl_Targets(mgl.drawFbo, &color, &depth);
    return color == mgl.encColor && depth == mgl.encDepth;
}
