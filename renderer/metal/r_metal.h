/* The renderer's OpenGL carried out in Metal (macOS, GL_BACKEND=metal; docs/renderer-metal.md). These files define the
 * GL 3.2 functions and the SDL_GL_* window functions the renderer and the map editor call, so librenderer serves them
 * and neither knows. A function the layer lacks fails the link; a value it lacks is named once in the log. */
#ifndef r_metal_h
#define r_metal_h
#ifdef __OBJC__ /* only the .m files of this folder include it */

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <OpenGL/gl3.h>
#include <OpenGL/gl3ext.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_metal.h>
#include <stdatomic.h>

#define MGL_FRAMES 3         // frames; the CPU runs at most this far ahead of the GPU
#define MGL_IDS 65536        // names per object kind
#define MGL_UNITS 32         // texture units
#define MGL_ATTRIBS 16       // vertex attributes
#define MGL_SLOTS 4          // vertex buffers one vertex array may read
#define MGL_CHUNK (4u << 20) // bytes; one piece of per-frame uniform memory
#define MGL_UNIFORMS 64      // uniforms of a program; the model shader has 31
#define MGL_SAMPLERS 16      // samplers of a program, Metal's own limit per stage
#define MGL_BIG 32           // matrices; a longer array (the bone palette) has a buffer of its own
enum { VB_UNIFORM = 1, VB_BIG = 2, VB_TEXELS = 3, VB_MISC = 4, VB_VERTEX = 8, VB_DEFAULT = 12 };

@interface MglBuffer : NSObject {
  @public
    id<MTLBuffer> buf;
    size_t size;
    uint64_t used;
}
@end
@interface MglTexture : NSObject {
  @public
    id<MTLTexture> tex;
    id<MTLBuffer> texels; /* RGBA32F data the shaders fetch by index lives in a buffer */
    id<MTLSamplerState> sampler;
    int width, height, levels, defined, maxLevel, minf, magf, wrapS, wrapT;
    float aniso;
    bool opaque;
    int texelLo, texelHi; /* rows written since texelSerial's command buffer began */
    uint64_t used, texelSerial;
}
@end
@interface MglFramebuffer : NSObject {
  @public
    MglTexture *color, *depth;
}
@end
typedef struct {
    bool on, norm;
    int size, type, stride, ofs;
    GLuint buffer;
} mglAttrib_t;
@interface MglArray : NSObject {
  @public
    mglAttrib_t attr[MGL_ATTRIBS];
    GLuint elements;
    bool dirty;
    int layout, slots;
    GLuint slotBuf[MGL_SLOTS];
    size_t slotOfs[MGL_SLOTS];
}
@end
@interface MglShader : NSObject {
  @public
    NSString *source;
    bool vertex;
}
@end
typedef struct {
    char name[48];
    GLenum type;
    int count, ofs, stride, samplerIndex;
    bool big;
} mglUniform_t;
typedef struct {
    uint64_t key;
    int layout;
    void *pipe;
} mglPipe_t;
typedef struct {
    bool vertex, fragment, texels;
    int unit;
} mglSampler_t;
@interface MglProgram : NSObject {
  @public
    MglShader *vs, *fs;
    NSMutableDictionary<NSString *, NSNumber *> *attribs;
    id<MTLFunction> vf, ff;
    NSString *log;
    mglUniform_t uni[MGL_UNIFORMS];
    int numUni;
    mglSampler_t samp[MGL_SAMPLERS];
    int numSamp;
    uint8_t *block, *big;
    int blockSize, bigUsed;
    bool blockDirty, bigDirty;
    uint32_t attribMask;
    mglPipe_t *pipes;
    int numPipes, capPipes;
}
@end

extern MglBuffer *__strong g_buf[MGL_IDS];
extern MglTexture *__strong g_tex[MGL_IDS];
extern MglTexture *__strong g_rb[4096];
extern MglFramebuffer *__strong g_fbo[4096];
extern MglArray *__strong g_vao[MGL_IDS];
extern MglShader *__strong g_shader[1024];
extern MglProgram *__strong g_prog[1024];

typedef struct {
    mglAttrib_t attr[MGL_ATTRIBS];
    uint8_t slot[MGL_ATTRIBS];
    int rel[MGL_ATTRIBS], stride[MGL_SLOTS];
    float scale[MGL_ATTRIBS];
} mglLayout_t;

typedef struct {
    id<MTLDevice> dev;
    id<MTLCommandQueue> queue;
    id<MTLCommandBuffer> cb, up;
    id<MTLRenderCommandEncoder> enc;
    id<MTLBlitCommandEncoder> upblit;
    id<MTLTexture> back, backDepth, encColor, encDepth, black;
    CAMetalLayer *layer;
    SDL_MetalView view;
    SDL_Window *window;
    dispatch_semaphore_t frames;
    uint64_t serial;
    _Atomic uint64_t done;
    bool flip;
    int targetH, targetW, interval;
    bool hdr; /* the window takes values above 1 (r_metal_hdr.m) */
    /* bindings and state */
    GLuint array, elements_, copyRead, unpack, pack, vao, prog, readFbo, drawFbo, rbo, unit, units[MGL_UNITS];
    bool blend, cull, depthTest, scissor, poly, a2c, dmask, cmask[4];
    GLenum src, dst, eq, dfunc, cullf;
    float polyFactor, polyUnits, clear[4];
    int vp[4], sc[4], unpackAlign, packAlign;
    /* what the open encoder has */
    void *ePipe, *eDepth, *eTexV[16], *eTexF[16], *eSampF[16];
    int eCull, ePoly, eWind;
    float ePolyF, ePolyU;
    MTLViewport eVp;
    MTLScissorRect eSc;
    void *eVb[MGL_SLOTS];
    size_t eVo[MGL_SLOTS];
    int eMiscLayout, eMiscFlip;
    MglProgram *eProg;
    bool fresh;
    /* uniform memory of this command buffer */
    id<MTLBuffer> chunk;
    size_t chunkUsed;
    NSMutableArray *chunks;
    id<MTLLibrary> util;
    NSMutableDictionary *samplers, *utilPipes;
    uint64_t queryNs[64];
    uint64_t querySerial[64];
    GLuint activeQuery;
} mglState_t;
extern mglState_t mgl;
extern _Atomic uint64_t g_gpuNs[64]; /* GPU time by command buffer serial, modulo 64 */
extern _Atomic uint64_t g_gpuSerial[64];

/* r_metal.m */
id<MTLBuffer> Mgl_TakeBuffer(size_t n);
void Mgl_GiveBuffer(id<MTLBuffer> buf, uint64_t serial);
bool Mgl_Busy(uint64_t used);
void Mgl_NeedCommands(void);
id<MTLBlitCommandEncoder> Mgl_UploadBlit(void);
void Mgl_EndPass(bool discardDepth);
void Mgl_Commit(bool wait);
void Mgl_Alloc(size_t n, id<MTLBuffer> *buf, size_t *ofs);
void Mgl_Targets(GLuint fbo, id<MTLTexture> *color, id<MTLTexture> *depth);
id<MTLTexture> Mgl_NewTexture(MTLPixelFormat format, int w, int h, int levels, bool target, bool opaque);
void Mgl_CopyTexture(id<MTLTexture> from, id<MTLTexture> to, int levels);
void Mgl_MakeTarget(MglTexture *t);
void Mgl_NeedBack(void);
void Mgl_OpenPass(bool clearColor, bool clearDepth);
bool Mgl_PassIsCurrent(void);
void Mgl_Once(char const *what, long value);
/* r_metal_glsl.m */
bool Mgl_Translate(MglProgram *p);
/* r_metal_draw.m */
id<MTLDepthStencilState> Mgl_Depth(MTLCompareFunction f, bool write);
bool Mgl_Scissor(MTLScissorRect *out);
id<MTLRenderPipelineState> Mgl_UtilPipe(NSString *frag, MTLPixelFormat cf, MTLPixelFormat df, int mask);
/* r_metal_buffer.m */
MglTexture *Mgl_NewTexObject(void);

#endif
#endif
