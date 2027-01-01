/* The window: SDL_GL_* over a CAMetalLayer, the frame limit and the renderer's GPU timer queries. */
#include "r_metal.h"

SDL_GLContext SDL_GL_CreateContext(SDL_Window *window) {
    if (!mgl.dev) {
        mgl.dev = MTLCreateSystemDefaultDevice();
        if (!mgl.dev) {
            SDL_SetError("no Metal device");
            return NULL;
        }
        mgl.queue = [mgl.dev newCommandQueue];
        mgl.frames = dispatch_semaphore_create(MGL_FRAMES);
        mgl.black = Mgl_NewTexture(MTLPixelFormatRGBA8Unorm, 1, 1, 1, false, false);
        uint32_t const px = 0xff000000;
        [mgl.black replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&px bytesPerRow:4];
        g_tex[0] = Mgl_NewTexObject();
    }
    mgl.window = window;
    mgl.view = SDL_Metal_CreateView(window);
    if (!mgl.view)
        return NULL;
    mgl.layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(mgl.view);
    mgl.layer.device = mgl.dev;
    mgl.layer.pixelFormat = mgl.hdr ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
    mgl.layer.framebufferOnly = NO;
    mgl.layer.opaque = YES;
    mgl.layer.maximumDrawableCount = 3;
    mgl.layer.displaySyncEnabled = NO;
    mgl.interval = 0;
    mgl.src = GL_ONE;
    mgl.dst = GL_ZERO;
    mgl.eq = GL_FUNC_ADD;
    mgl.dfunc = GL_LESS;
    mgl.cullf = GL_BACK;
    mgl.dmask = true;
    memset(mgl.cmask, 1, sizeof(mgl.cmask));
    mgl.blend = mgl.cull = mgl.depthTest = mgl.scissor = mgl.poly = false;
    mgl.unpackAlign = mgl.packAlign = 4;
    mgl.array = mgl.unpack = mgl.pack = mgl.copyRead = mgl.vao = mgl.prog = mgl.drawFbo = mgl.readFbo = 0;
    mgl.rbo = mgl.unit = 0;
    memset(mgl.units, 0, sizeof(mgl.units));
    mgl.polyFactor = mgl.polyUnits = 0;
    memset(mgl.clear, 0, sizeof(mgl.clear));
    Mgl_NeedBack();
    mgl.vp[0] = mgl.vp[1] = 0;
    mgl.vp[2] = (int)mgl.back.width;
    mgl.vp[3] = (int)mgl.back.height;
    memcpy(mgl.sc, mgl.vp, sizeof(mgl.sc));
    fprintf(stderr, "Metal: drawing on %s\n", mgl.dev.name.UTF8String);
    return (SDL_GLContext)mgl.view;
}
/* A context's objects go with it, as GL's do. */
void SDL_GL_DeleteContext(SDL_GLContext context) {
    (void)context;
    Mgl_Commit(true);
    mgl.eProg = nil;
    for (int i = 1; i < MGL_IDS; i++) {
        g_buf[i] = nil;
        g_tex[i] = nil;
        g_vao[i] = nil;
    }
    for (int i = 0; i < 4096; i++) {
        g_rb[i] = nil;
        g_fbo[i] = nil;
    }
    for (int i = 0; i < 1024; i++) {
        g_shader[i] = nil;
        g_prog[i] = nil;
    }
    mgl.back = mgl.backDepth = nil;
    mgl.hdr = false;
    mgl.layer = nil;
    if (mgl.view)
        SDL_Metal_DestroyView(mgl.view);
    mgl.view = NULL;
    mgl.window = NULL;
}
/* The launcher and the editor ask for the window. The executable links librenderer before SDL, so it gets this one. */
SDL_Window *SDL_GL_GetCurrentWindow(void) { return mgl.window; }
SDL_GLContext SDL_GL_GetCurrentContext(void) { return (SDL_GLContext)mgl.view; }
int SDL_GL_MakeCurrent(SDL_Window *window, SDL_GLContext context) {
    (void)window;
    (void)context;
    return 0;
}
int SDL_GL_SetAttribute(SDL_GLattr a, int v) {
    (void)a;
    (void)v;
    return 0;
}
int SDL_GL_GetAttribute(SDL_GLattr a, int *v) {
    (void)a;
    *v = 0;
    return 0;
}
int SDL_GL_SetSwapInterval(int n) {
    mgl.interval = n;
    mgl.layer.displaySyncEnabled = n != 0;
    return 0;
}
int SDL_GL_GetSwapInterval(void) { return mgl.interval; }
void SDL_GL_GetDrawableSize(SDL_Window *window, int *w, int *h) { SDL_Metal_GetDrawableSize(window, w, h); }
void *SDL_GL_GetProcAddress(char const *name) {
#define P(f)                                                                                                           \
    if (!strcmp(name, #f))                                                                                             \
        return (void *)f;
    P(glGenQueries)
    P(glDeleteQueries) P(glBeginQuery) P(glEndQuery) P(glGetQueryiv) P(glGetQueryObjectuiv) P(glGetQueryObjectui64v)
#undef P
        return NULL;
}
static bool Mgl_Visible(void) {
    if (SDL_GetWindowFlags(mgl.window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))
        return false;
    NSWindow *w = [(__bridge NSView *)mgl.view window];
    return w && (w.occlusionState & NSWindowOcclusionStateVisible);
}
void SDL_GL_SwapWindow(SDL_Window *window) {
    (void)window;
    Mgl_NeedCommands();
    Mgl_EndPass(!mgl.drawFbo);
    @autoreleasepool {
        /* A covered window gets no drawable for a second at a time; the game goes on without showing the frame. */
        id<CAMetalDrawable> d = Mgl_Visible() ? [mgl.layer nextDrawable] : nil;
        if (d) {
            id<MTLBlitCommandEncoder> b = [mgl.cb blitCommandEncoder];
            id<MTLTexture> t = d.texture;
            [b copyFromTexture:mgl.back sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(MIN(t.width, mgl.back.width), MIN(t.height, mgl.back.height), 1)
                        toTexture:t
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [b endEncoding];
            [mgl.cb presentDrawable:d];
            if (getenv("OWW_METAL_STATS")) {
                static _Atomic int shown, dropped;
                static uint64_t next;
                int const n = atomic_load(&shown);
                [d addPresentedHandler:^(id<MTLDrawable> x) {
                    atomic_fetch_add(x.presentedTime > 0 ? &shown : &dropped, 1);
                }];
                if (SDL_GetTicks64() >= next) {
                    fprintf(stderr, "Metal: %d frames shown, %d dropped, %dx%d, %.1f s\n", n, atomic_load(&dropped),
                        (int)t.width, (int)t.height, SDL_GetTicks64() / 1000.0);
                    next = SDL_GetTicks64() + 1000;
                }
            }
        }
        dispatch_semaphore_t frames = mgl.frames;
        [mgl.cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
            (void)c;
            dispatch_semaphore_signal(frames);
        }];
        Mgl_Commit(false);
    }
    dispatch_semaphore_wait(mgl.frames, DISPATCH_TIME_FOREVER);
    Mgl_NeedBack();
}
