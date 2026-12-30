/* Pipelines, vertex layouts, draws, clears and blits. */
#include "r_metal.h"

static mglLayout_t g_layout[512];
static int g_layouts;
static MTLCompareFunction Mgl_Compare(GLenum f) {
    switch (f) {
        case GL_NEVER: return 0;
        case GL_LESS: return 1;
        case GL_EQUAL: return 2;
        case GL_LEQUAL: return 3;
        case GL_GREATER: return 4;
        case GL_NOTEQUAL: return 5;
        case GL_GEQUAL: return 6;
        default: return 7;
    }
}
id<MTLDepthStencilState> Mgl_Depth(MTLCompareFunction f, bool write) {
    static id<MTLDepthStencilState> cache[16];
    int const k = (int)f * 2 + write;
    if (!cache[k]) {
        MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
        d.depthCompareFunction = f;
        d.depthWriteEnabled = write;
        cache[k] = [mgl.dev newDepthStencilStateWithDescriptor:d];
    }
    return cache[k];
}
static MTLBlendFactor Mgl_Factor(GLenum f) {
    switch (f) {
        case GL_ZERO: return MTLBlendFactorZero;
        case GL_ONE: return MTLBlendFactorOne;
        case GL_SRC_COLOR: return MTLBlendFactorSourceColor;
        case GL_ONE_MINUS_SRC_COLOR: return MTLBlendFactorOneMinusSourceColor;
        case GL_SRC_ALPHA: return MTLBlendFactorSourceAlpha;
        case GL_ONE_MINUS_SRC_ALPHA: return MTLBlendFactorOneMinusSourceAlpha;
        case GL_DST_COLOR: return MTLBlendFactorDestinationColor;
        case GL_ONE_MINUS_DST_COLOR: return MTLBlendFactorOneMinusDestinationColor;
        case GL_DST_ALPHA: return MTLBlendFactorDestinationAlpha;
        case GL_ONE_MINUS_DST_ALPHA: return MTLBlendFactorOneMinusDestinationAlpha;
        default: Mgl_Once("blend factor", f); return MTLBlendFactorOne;
    }
}
static id<MTLSamplerState> Mgl_Sampler(MglTexture *t) {
    if (t->sampler)
        return t->sampler;
    bool const mips = t->minf != GL_LINEAR && t->minf != GL_NEAREST;
    int const last = MIN(t->maxLevel, MAX(t->defined, 1) - 1);
    NSString *key = [NSString
        stringWithFormat:@"%x %x %x %x %d %g", t->minf, t->magf, t->wrapS, t->wrapT, mips ? last : 0, t->aniso];
    if (!mgl.samplers)
        mgl.samplers = [NSMutableDictionary new];
    if (!mgl.samplers[key]) {
        MTLSamplerDescriptor *d = [MTLSamplerDescriptor new];
        d.minFilter = t->minf == GL_NEAREST || t->minf == GL_NEAREST_MIPMAP_NEAREST ||
                              t->minf == GL_NEAREST_MIPMAP_LINEAR
                          ? MTLSamplerMinMagFilterNearest
                          : MTLSamplerMinMagFilterLinear;
        d.magFilter = t->magf == GL_NEAREST ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
        d.mipFilter = !mips ? MTLSamplerMipFilterNotMipmapped
                      : t->minf == GL_LINEAR_MIPMAP_LINEAR || t->minf == GL_NEAREST_MIPMAP_LINEAR
                          ? MTLSamplerMipFilterLinear
                          : MTLSamplerMipFilterNearest;
        d.sAddressMode = t->wrapS == GL_REPEAT            ? MTLSamplerAddressModeRepeat
                         : t->wrapS == GL_MIRRORED_REPEAT ? MTLSamplerAddressModeMirrorRepeat
                                                          : MTLSamplerAddressModeClampToEdge;
        d.tAddressMode = t->wrapT == GL_REPEAT            ? MTLSamplerAddressModeRepeat
                         : t->wrapT == GL_MIRRORED_REPEAT ? MTLSamplerAddressModeMirrorRepeat
                                                          : MTLSamplerAddressModeClampToEdge;
        d.lodMaxClamp = mips ? last : 0;
        d.maxAnisotropy = (NSUInteger)MAX(1, MIN(16, t->aniso));
        mgl.samplers[key] = [mgl.dev newSamplerStateWithDescriptor:d];
    }
    return t->sampler = mgl.samplers[key];
}

static MTLVertexFormat Mgl_VertexFormat(mglAttrib_t const *a, float *scale) {
    *scale = 1;
    int const n = a->size - 1;
    static MTLVertexFormat const f[] = { MTLVertexFormatFloat, MTLVertexFormatFloat2, MTLVertexFormatFloat3,
        MTLVertexFormatFloat4 };
    static MTLVertexFormat const ub[] = { MTLVertexFormatUCharNormalized, MTLVertexFormatUChar2Normalized,
        MTLVertexFormatUChar3Normalized, MTLVertexFormatUChar4Normalized };
    static MTLVertexFormat const ss[] = { MTLVertexFormatShortNormalized, MTLVertexFormatShort2Normalized,
        MTLVertexFormatShort3Normalized, MTLVertexFormatShort4Normalized };
    static MTLVertexFormat const us[] = { MTLVertexFormatUShortNormalized, MTLVertexFormatUShort2Normalized,
        MTLVertexFormatUShort3Normalized, MTLVertexFormatUShort4Normalized };
    switch (a->type) {
        case GL_FLOAT: return f[n];
        case GL_UNSIGNED_BYTE:
            if (!a->norm)
                *scale = 255;
            return ub[n];
        case GL_SHORT:
            if (!a->norm)
                *scale = 32767;
            return ss[n];
        case GL_UNSIGNED_SHORT:
            if (!a->norm)
                *scale = 65535;
            return us[n];
        default: Mgl_Once("vertex type", a->type); return f[n];
    }
}
static void Mgl_ResolveArray(MglArray *v) {
    mglLayout_t l;
    memset(&l, 0, sizeof(l));
    v->slots = 0;
    v->dirty = false;
    for (int i = 0; i < MGL_ATTRIBS; i++) {
        l.scale[i] = 1;
        mglAttrib_t const *a = v->attr + i;
        if (!a->on)
            continue;
        int s = 0;
        for (; s < v->slots; s++)
            if (v->slotBuf[s] == a->buffer && l.stride[s] == a->stride &&
                llabs((long long)a->ofs - (long long)v->slotOfs[s]) < a->stride)
                break;
        if (s == v->slots) {
            if (s == MGL_SLOTS) {
                Mgl_Once("vertex buffers", s);
                continue;
            }
            v->slotBuf[s] = a->buffer;
            l.stride[s] = a->stride;
            v->slotOfs[s] = a->ofs;
            v->slots++;
        }
        if ((size_t)a->ofs < v->slotOfs[s])
            v->slotOfs[s] = a->ofs;
        l.attr[i] = *a;
        l.attr[i].buffer = 0;
        l.attr[i].ofs = 0;
        l.slot[i] = (uint8_t)s;
    }
    for (int i = 0; i < MGL_ATTRIBS; i++)
        if (l.attr[i].on) {
            l.rel[i] = v->attr[i].ofs - (int)v->slotOfs[l.slot[i]];
            Mgl_VertexFormat(&l.attr[i], &l.scale[i]);
        }
    for (int i = 0; i < g_layouts; i++)
        if (!memcmp(&g_layout[i], &l, sizeof(l))) {
            v->layout = i;
            return;
        }
    if (g_layouts == 512) {
        fprintf(stderr, "Metal: too many vertex layouts\n");
        abort();
    }
    g_layout[g_layouts] = l;
    v->layout = g_layouts++;
}
static void *Mgl_Pipeline(MglProgram *p, int layout) {
    MTLPixelFormat const cf = mgl.encColor ? mgl.encColor.pixelFormat : 0,
                         df = mgl.encDepth ? mgl.encDepth.pixelFormat : 0;
    int const mask = (mgl.cmask[0] ? MTLColorWriteMaskRed : 0) | (mgl.cmask[1] ? MTLColorWriteMaskGreen : 0) |
                     (mgl.cmask[2] ? MTLColorWriteMaskBlue : 0) | (mgl.cmask[3] ? MTLColorWriteMaskAlpha : 0);
    uint64_t key = (uint64_t)cf | (uint64_t)df << 10 | (uint64_t)mask << 20;
    if (mgl.blend)
        key |= (uint64_t)1 << 24 | (uint64_t)Mgl_Factor(mgl.src) << 25 | (uint64_t)Mgl_Factor(mgl.dst) << 31 |
               (uint64_t)(mgl.eq == GL_MAX        ? 2
                          : mgl.eq == GL_FUNC_ADD ? 0
                                                  : 3)
                   << 37;
    for (int i = 0; i < p->numPipes; i++)
        if (p->pipes[i].key == key && p->pipes[i].layout == layout)
            return p->pipes[i].pipe;
    @autoreleasepool {
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = p->vf;
        d.fragmentFunction = p->ff;
        d.depthAttachmentPixelFormat = df;
        MTLRenderPipelineColorAttachmentDescriptor *c = d.colorAttachments[0];
        c.pixelFormat = cf;
        if (cf) {
            c.writeMask = mask;
            c.blendingEnabled = mgl.blend;
            if (mgl.blend) {
                if (mgl.eq != GL_FUNC_ADD && mgl.eq != GL_MAX)
                    Mgl_Once("blend equation", mgl.eq);
                c.rgbBlendOperation = c.alphaBlendOperation = mgl.eq == GL_MAX ? MTLBlendOperationMax
                                                                               : MTLBlendOperationAdd;
                c.sourceRGBBlendFactor = c.sourceAlphaBlendFactor = Mgl_Factor(mgl.src);
                c.destinationRGBBlendFactor = c.destinationAlphaBlendFactor = Mgl_Factor(mgl.dst);
            }
        }
        MTLVertexDescriptor *v = [MTLVertexDescriptor vertexDescriptor];
        mglLayout_t const *l = &g_layout[layout];
        bool fallback = false;
        for (int i = 0; i < MGL_ATTRIBS; i++) {
            if (!(p->attribMask & 1u << i))
                continue;
            if (l->attr[i].on) {
                float s;
                v.attributes[i].format = Mgl_VertexFormat(&l->attr[i], &s);
                v.attributes[i].offset = l->rel[i];
                v.attributes[i].bufferIndex = VB_VERTEX + l->slot[i];
                v.layouts[VB_VERTEX + l->slot[i]].stride = l->stride[l->slot[i]];
            } else {
                v.attributes[i].format = MTLVertexFormatFloat4;
                v.attributes[i].bufferIndex = VB_DEFAULT;
                fallback = true;
            }
        }
        if (fallback) {
            v.layouts[VB_DEFAULT].stride = 16;
            v.layouts[VB_DEFAULT].stepFunction = MTLVertexStepFunctionConstant;
            v.layouts[VB_DEFAULT].stepRate = 0;
        }
        d.vertexDescriptor = v;
        NSError *e = nil;
        id<MTLRenderPipelineState> s = [mgl.dev newRenderPipelineStateWithDescriptor:d error:&e];
        if (!s) {
            fprintf(stderr, "Metal: pipeline: %s\n", e.localizedDescription.UTF8String);
            abort();
        }
        if (p->numPipes == p->capPipes)
            p->pipes = realloc(p->pipes, (p->capPipes = p->capPipes ? p->capPipes * 2 : 8) * sizeof(*p->pipes));
        p->pipes[p->numPipes++] = (mglPipe_t){ key, layout, (__bridge_retained void *)s };
        return p->pipes[p->numPipes - 1].pipe;
    }
}

bool Mgl_Scissor(MTLScissorRect *out) {
    long x0 = 0, y0 = 0, x1 = mgl.targetW, y1 = mgl.targetH;
    if (mgl.scissor) {
        long const y = mgl.flip ? mgl.sc[1] : (long)mgl.targetH - mgl.sc[1] - mgl.sc[3];
        x0 = MAX(x0, mgl.sc[0]);
        y0 = MAX(y0, y);
        x1 = MIN(x1, (long)mgl.sc[0] + mgl.sc[2]);
        y1 = MIN(y1, y + mgl.sc[3]);
    }
    if (x1 <= x0 || y1 <= y0)
        return false;
    *out = (MTLScissorRect){ x0, y0, x1 - x0, y1 - y0 };
    return true;
}
static bool Mgl_PrepareDraw(void) {
    MglProgram *p = g_prog[mgl.prog];
    MglArray *v = g_vao[mgl.vao];
    if (!p || !p->vf || !v)
        return false;
    if (!Mgl_PassIsCurrent())
        Mgl_OpenPass(false, false);
    MTLScissorRect sc;
    if (!Mgl_Scissor(&sc))
        return false;
    if (v->dirty)
        Mgl_ResolveArray(v);
    id<MTLRenderCommandEncoder> e = mgl.enc;
    void *pipe = Mgl_Pipeline(p, v->layout);
    if (pipe != mgl.ePipe)
        [e setRenderPipelineState:(__bridge id<MTLRenderPipelineState>)(mgl.ePipe = pipe)];
    void *ds = (__bridge void *)Mgl_Depth(
        mgl.depthTest && mgl.encDepth ? Mgl_Compare(mgl.dfunc) : MTLCompareFunctionAlways,
        mgl.depthTest && mgl.dmask && mgl.encDepth);
    if (ds != mgl.eDepth)
        [e setDepthStencilState:(__bridge id<MTLDepthStencilState>)(mgl.eDepth = ds)];
    int const cull = !mgl.cull               ? 0
                     : mgl.cullf == GL_FRONT ? 1
                                             : 2,
              wind = mgl.flip ? MTLWindingClockwise : MTLWindingCounterClockwise;
    if (cull != mgl.eCull)
        [e setCullMode:(MTLCullMode)(mgl.eCull = cull)];
    if (wind != mgl.eWind)
        [e setFrontFacingWinding:(MTLWinding)(mgl.eWind = wind)];
    if ((int)mgl.poly != mgl.ePoly || (mgl.poly && (mgl.ePolyF != mgl.polyFactor || mgl.ePolyU != mgl.polyUnits))) {
        mgl.ePoly = mgl.poly;
        mgl.ePolyF = mgl.polyFactor;
        mgl.ePolyU = mgl.polyUnits;
        [e setDepthBias:mgl.poly ? mgl.polyUnits : 0 slopeScale:mgl.poly ? mgl.polyFactor : 0 clamp:0];
    }
    MTLViewport const vp = { mgl.vp[0], mgl.flip ? mgl.vp[1] : mgl.targetH - mgl.vp[1] - mgl.vp[3], mgl.vp[2],
        mgl.vp[3], 0, 1 };
    if (memcmp(&vp, &mgl.eVp, sizeof(vp)))
        [e setViewport:mgl.eVp = vp];
    if (memcmp(&sc, &mgl.eSc, sizeof(sc)))
        [e setScissorRect:mgl.eSc = sc];
    for (int i = 0; i < p->numSamp; i++) {
        mglSampler_t const *s = p->samp + i;
        if (!s->vertex && !s->fragment)
            continue;
        MglTexture *t = g_tex[mgl.units[s->unit & (MGL_UNITS - 1)]];
        if (s->texels) {
            if (t && t->texels) {
                void *b = (__bridge void *)t->texels;
                if (mgl.eTexV[i] != b) {
                    mgl.eTexV[i] = b;
                    [e setVertexBuffer:t->texels offset:0 atIndex:VB_TEXELS];
                }
                t->used = t->texelSerial = mgl.serial;
            }
            continue;
        }
        id<MTLTexture> mt = t && t->tex ? t->tex : mgl.black;
        id<MTLSamplerState> ss = Mgl_Sampler(t && t->tex ? t : g_tex[0]);
        void *m = (__bridge void *)mt, *sp = (__bridge void *)ss;
        if (t)
            t->used = mgl.serial;
        if (s->fragment) {
            if (mgl.eTexF[i] != m) {
                mgl.eTexF[i] = m;
                [e setFragmentTexture:mt atIndex:i];
            }
            if (mgl.eSampF[i] != sp) {
                mgl.eSampF[i] = sp;
                [e setFragmentSamplerState:ss atIndex:i];
            }
        }
        if (s->vertex && mgl.eTexV[i] != m) {
            mgl.eTexV[i] = m;
            [e setVertexTexture:mt atIndex:i];
            [e setVertexSamplerState:ss atIndex:i];
        }
    }
    if (mgl.eProg != p || p->blockDirty) {
        id<MTLBuffer> b;
        size_t o;
        Mgl_Alloc(p->blockSize, &b, &o);
        memcpy((uint8_t *)b.contents + o, p->block, p->blockSize);
        p->blockDirty = false;
        [e setVertexBuffer:b offset:o atIndex:VB_UNIFORM];
        [e setFragmentBuffer:b offset:o atIndex:VB_UNIFORM];
    }
    if (p->big ? mgl.eProg != p || p->bigDirty : mgl.fresh) {
        id<MTLBuffer> b;
        size_t o;
        size_t const n = p->big ? p->bigUsed : 64;
        Mgl_Alloc(n, &b, &o);
        if (p->big)
            memcpy((uint8_t *)b.contents + o, p->big, n);
        p->bigDirty = false;
        [e setVertexBuffer:b offset:o atIndex:VB_BIG];
    }
    if (mgl.fresh) {
        static float const def[4] = { 0, 0, 0, 1 };
        [e setVertexBytes:def length:16 atIndex:VB_DEFAULT];
    }
    mgl.eProg = p;
    mgl.fresh = false;
    if (mgl.eMiscLayout != v->layout || mgl.eMiscFlip != mgl.flip) {
        struct {
            float flip, height, pad[2], scale[16];
        } m = { mgl.flip ? -1.0f : 1.0f, mgl.targetH };
        memcpy(m.scale, g_layout[v->layout].scale, sizeof(m.scale));
        [e setVertexBytes:&m length:sizeof(m) atIndex:VB_MISC];
        [e setFragmentBytes:&m length:sizeof(m) atIndex:VB_MISC];
        mgl.eMiscLayout = v->layout;
        mgl.eMiscFlip = mgl.flip;
    }
    for (int i = 0; i < v->slots; i++) {
        MglBuffer *b = g_buf[v->slotBuf[i]];
        if (!b || !b->buf)
            return false;
        void *k = (__bridge void *)b->buf;
        b->used = mgl.serial;
        if (mgl.eVb[i] != k) {
            [e setVertexBuffer:b->buf offset:v->slotOfs[i] atIndex:VB_VERTEX + i];
            mgl.eVb[i] = k;
            mgl.eVo[i] = v->slotOfs[i];
        } else if (mgl.eVo[i] != v->slotOfs[i]) {
            [e setVertexBufferOffset:v->slotOfs[i] atIndex:VB_VERTEX + i];
            mgl.eVo[i] = v->slotOfs[i];
        }
    }
    return true;
}
static MTLPrimitiveType Mgl_Primitive(GLenum m) {
    switch (m) {
        case GL_TRIANGLES: return MTLPrimitiveTypeTriangle;
        case GL_TRIANGLE_STRIP: return MTLPrimitiveTypeTriangleStrip;
        case GL_LINES: return MTLPrimitiveTypeLine;
        case GL_LINE_STRIP: return MTLPrimitiveTypeLineStrip;
        case GL_POINTS: return MTLPrimitiveTypePoint;
        default: Mgl_Once("primitive", m); return MTLPrimitiveTypeTriangle;
    }
}
static void Mgl_DrawFan(GLint first, GLsizei count) {
    if (count < 3)
        return;
    id<MTLBuffer> b;
    size_t o;
    int const n = (count - 2) * 3;
    Mgl_Alloc(n * 4, &b, &o);
    uint32_t *x = (uint32_t *)((uint8_t *)b.contents + o);
    for (int i = 0; i < count - 2; i++)
        x[i * 3] = first, x[i * 3 + 1] = first + i + 1, x[i * 3 + 2] = first + i + 2;
    [mgl.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:n indexType:MTLIndexTypeUInt32 indexBuffer:b
                 indexBufferOffset:o];
}
void glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instances) {
    if (count <= 0 || instances <= 0 || !Mgl_PrepareDraw())
        return;
    if (mode == GL_TRIANGLE_FAN) {
        Mgl_DrawFan(first, count);
        return;
    }
    [mgl.enc drawPrimitives:Mgl_Primitive(mode) vertexStart:first vertexCount:count instanceCount:instances];
}
void glDrawArrays(GLenum mode, GLint first, GLsizei count) { glDrawArraysInstanced(mode, first, count, 1); }
void glMultiDrawArrays(GLenum mode, GLint const *first, GLsizei const *count, GLsizei n) {
    if (n <= 0 || !Mgl_PrepareDraw())
        return;
    MTLPrimitiveType const p = Mgl_Primitive(mode);
    for (int i = 0; i < n; i++)
        if (count[i] > 0)
            [mgl.enc drawPrimitives:p vertexStart:first[i] vertexCount:count[i]];
}
void glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, void const *ofs, GLsizei instances) {
    MglArray *v = g_vao[mgl.vao];
    MglBuffer *ib = v ? g_buf[v->elements] : nil;
    if (count <= 0 || instances <= 0 || !ib || !ib->buf || !Mgl_PrepareDraw())
        return;
    if (type == GL_UNSIGNED_BYTE) {
        Mgl_Once("index type", type);
        return;
    }
    ib->used = mgl.serial;
    [mgl.enc drawIndexedPrimitives:Mgl_Primitive(mode) indexCount:count
                         indexType:type == GL_UNSIGNED_INT ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                       indexBuffer:ib->buf
                 indexBufferOffset:(size_t)ofs
                     instanceCount:instances];
}
void glDrawElements(GLenum mode, GLsizei count, GLenum type, void const *ofs) {
    glDrawElementsInstanced(mode, count, type, ofs, 1);
}

id<MTLRenderPipelineState> Mgl_UtilPipe(NSString *frag, MTLPixelFormat cf, MTLPixelFormat df, int mask) {
    if (!mgl.util) {
        NSError *e = nil;
        mgl.util = [mgl.dev newLibraryWithSource:
                @"#include <metal_stdlib>\nusing namespace metal; struct O { float4 pos [[position]]; float2 uv; };\n"
                 "vertex O full(uint i [[vertex_id]], constant float4 &r [[buffer(0)]]) { float2 p = float2(i & 1, i >> 1); O o; o.pos = float4(p * 2 - 1, 1, 1); o.pos.y = -o.pos.y; o.uv = mix(r.xy, r.zw, p); return o; }\n"
                 "fragment float4 fill(constant float4 &c [[buffer(0)]]) { return c; }\n"
                 "fragment float4 copy(O in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s, in.uv); }\n"
                                         options:nil
                                           error:&e];
        if (!mgl.util) {
            fprintf(stderr, "Metal: %s\n", e.localizedDescription.UTF8String);
            abort();
        }
        mgl.utilPipes = [NSMutableDictionary new];
    }
    NSString *k = [NSString stringWithFormat:@"%@ %d %d %d", frag, (int)cf, (int)df, mask];
    if (!mgl.utilPipes[k]) {
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [mgl.util newFunctionWithName:@"full"];
        d.fragmentFunction = [mgl.util newFunctionWithName:frag];
        d.colorAttachments[0].pixelFormat = cf;
        if (cf)
            d.colorAttachments[0].writeMask = mask;
        d.depthAttachmentPixelFormat = df;
        mgl.utilPipes[k] = [mgl.dev newRenderPipelineStateWithDescriptor:d error:NULL];
    }
    return mgl.utilPipes[k];
}
void glClear(GLbitfield bits) {
    id<MTLTexture> color, depth;
    if (mgl.drawFbo)
        Mgl_MakeTarget(g_fbo[mgl.drawFbo]->color);
    Mgl_Targets(mgl.drawFbo, &color, &depth);
    int const mask = (mgl.cmask[0] ? 8 : 0) | (mgl.cmask[1] ? 4 : 0) | (mgl.cmask[2] ? 2 : 0) | (mgl.cmask[3] ? 1 : 0);
    bool const c = (bits & GL_COLOR_BUFFER_BIT) && color && mask,
               d = (bits & GL_DEPTH_BUFFER_BIT) && depth && mgl.dmask;
    if (!c && !d)
        return;
    id<MTLTexture> any = color ? color : depth;
    mgl.targetW = (int)any.width;
    mgl.targetH = (int)any.height;
    mgl.flip = mgl.drawFbo != 0;
    MTLScissorRect sc;
    if (!Mgl_Scissor(&sc))
        return;
    bool const whole = !sc.x && !sc.y && sc.width == any.width && sc.height == any.height && (!c || mask == 15),
               same = Mgl_PassIsCurrent();
    if (whole && !same) {
        Mgl_OpenPass(c, d);
        return;
    }
    if (!same)
        Mgl_OpenPass(false, false);
    @autoreleasepool {
        float const r[4] = { 0 };
        [mgl.enc setRenderPipelineState:Mgl_UtilPipe(@"fill", color ? color.pixelFormat : 0,
                                            depth ? depth.pixelFormat : 0, c ? mask : 0)];
        [mgl.enc setDepthStencilState:Mgl_Depth(MTLCompareFunctionAlways, d)];
        [mgl.enc setCullMode:MTLCullModeNone];
        [mgl.enc setDepthBias:0 slopeScale:0 clamp:0];
        [mgl.enc setViewport:(MTLViewport){ 0, 0, mgl.targetW, mgl.targetH, 0, 1 }];
        [mgl.enc setScissorRect:sc];
        [mgl.enc setVertexBytes:r length:16 atIndex:0];
        [mgl.enc setFragmentBytes:mgl.clear length:16 atIndex:0];
        [mgl.enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    mgl.ePipe = mgl.eDepth = NULL;
    mgl.eCull = mgl.ePoly = -1;
    mgl.eVp.width = -1;
    mgl.eSc.width = (NSUInteger)-1;
}
void glClearBufferfv(GLenum buffer, GLint index, GLfloat const *v) {
    float old[4];
    memcpy(old, mgl.clear, sizeof(old));
    if (buffer != GL_COLOR || index)
        Mgl_Once("clear buffer", buffer);
    memcpy(mgl.clear, v, sizeof(old));
    glClear(GL_COLOR_BUFFER_BIT);
    memcpy(mgl.clear, old, sizeof(old));
}
