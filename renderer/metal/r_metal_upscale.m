/* Apple's own upscaler, MetalFX (r_upscale 2), in place of FSR 1's EASU pass (renderer/r_post.c). */
#include "r_metal.h"
#import <MetalFX/MetalFX.h>
#include "r_metal_upscale.h"

static id g_scaler;

static API_AVAILABLE(macos(13.0)) id<MTLFXSpatialScaler> Mgl_Scaler(id<MTLTexture> from, int w, int h) {
    static bool refused;
    id<MTLFXSpatialScaler> s = g_scaler;
    if (refused || (s && s.inputWidth == from.width && s.inputHeight == from.height && s.outputWidth == w &&
                       s.outputHeight == h && s.colorTextureFormat == from.pixelFormat))
        return refused ? nil : s;
    MTLFXSpatialScalerDescriptor *d = [MTLFXSpatialScalerDescriptor new];
    d.colorTextureFormat = d.outputTextureFormat = from.pixelFormat;
    d.inputWidth = from.width, d.inputHeight = from.height;
    d.outputWidth = w, d.outputHeight = h;
    d.colorProcessingMode = from.pixelFormat == MTLPixelFormatRGBA16Float ? MTLFXSpatialScalerColorProcessingModeHDR
                                                                         : MTLFXSpatialScalerColorProcessingModePerceptual;
    g_scaler = [MTLFXSpatialScalerDescriptor supportsDevice:mgl.dev] ? [d newSpatialScalerWithDevice:mgl.dev] : nil;
    refused = !g_scaler;
    fprintf(stderr, "Metal: MetalFX %dx%d -> %dx%d%s\n", (int)from.width, (int)from.height, w, h,
        refused ? " unavailable, FSR 1 instead" : "");
    return g_scaler;
}

/* `to` keeps its size and format; its storage is made again once, as the scaler may write it in its own way. */
bool R_MetalUpscale(unsigned from_id, unsigned to_id) {
    MglTexture *from = g_tex[from_id], *to = g_tex[to_id];
    if (!from || !to || !from->tex || !to->tex)
        return false;
    if (@available(macOS 13.0, *)) {
        id<MTLFXSpatialScaler> s = Mgl_Scaler(from->tex, to->width, to->height);
        if (!s)
            return false;
        MTLTextureUsage const need = s.outputTextureUsage | MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        Mgl_NeedCommands();
        Mgl_EndPass(false);
        @autoreleasepool {
            if ((to->tex.usage & need) != need || to->tex.storageMode != MTLStorageModePrivate) {
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:from->tex.pixelFormat
                                                                                             width:to->width
                                                                                            height:to->height
                                                                                         mipmapped:NO];
                d.usage = need;
                d.storageMode = MTLStorageModePrivate;
                /* FSR needs the original target when the private allocation fails. */
                id<MTLTexture> output = [mgl.dev newTextureWithDescriptor:d];
                if (!output) {
                    fprintf(stderr, "Metal: cannot allocate %dx%d MetalFX output, using FSR 1\n", (int)to->width, (int)to->height);
                    return false;
                }
                to->tex = output;
            }
            s.colorTexture = from->tex;
            s.outputTexture = to->tex;
            [s encodeToCommandBuffer:mgl.cb];
        }
        from->used = to->used = mgl.serial;
        return true;
    }
    return false;
}
