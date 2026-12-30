/* GLSL to Metal, at run time as a GL driver does it. The renderer's shaders are plain enough that a translation is each
 * stage wrapped in a struct: its inputs, outputs, samplers and uniforms become members, its functions methods, and
 * the prelude gives Metal's types and functions their GLSL names. What it does not know fails the program's link. */
#include "r_metal.h"

#define COMPARE(name, op) \
    "static bvec2 " name "(vec2 a, vec2 b) { return a " op " b; }\n" \
    "static bvec3 " name "(vec3 a, vec3 b) { return a " op " b; }\n" \
    "static bvec4 " name "(vec4 a, vec4 b) { return a " op " b; }\n"
#define MODULO(type) "static " type " mod(" type " a, float b) { return a - b * floor(a / b); }\n"

/* A name with a trailing underscore stands in for a GLSL constructor or function Metal spells the same but calls
 * otherwise. A framebuffer's row 0 is GL's bottom row and the window's its top (Mgl_OpenPass): Misc turns positions,
 * gl_FragCoord and dFdy the right way up in both. */
static NSString *const k_prelude =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "typedef float2 vec2; typedef float3 vec3; typedef float4 vec4; typedef int2 ivec2;\n"
     "typedef bool2 bvec2; typedef bool3 bvec3; typedef bool4 bvec4;\n"
     "typedef float3x3 mat3; typedef float4x4 mat4;\n"
     "struct sampler2D { texture2d<float> t; sampler s; };\n"
     "struct texels2D { constant float4 *p; };\n"
     "static vec4 tex_(sampler2D s, vec2 uv) { return s.t.sample(s.s, uv); }\n"
     "static vec4 tex_(sampler2D s, vec2 uv, float b) { return s.t.sample(s.s, uv, bias(b)); }\n"
     "static vec4 texelFetch(texels2D s, ivec2 at, int) { return s.p[at.y * 1024 + at.x]; }\n"
     "static float atan(float y, float x) { return atan2(y, x); }\n"
     "static float inversesqrt(float x) { return rsqrt(x); }\n"
     MODULO("float") MODULO("vec2") MODULO("vec3")
     COMPARE("lessThan", "<") COMPARE("greaterThan", ">") COMPARE("lessThanEqual", "<=")
     COMPARE("greaterThanEqual", ">=") COMPARE("equal", "==") COMPARE("notEqual", "!=")
     "static mat3 mat3_(mat4 m) { return mat3(m[0].xyz, m[1].xyz, m[2].xyz); }\n"
     "static mat3 mat3_(vec3 a, vec3 b, vec3 c) { return mat3(a, b, c); }\n"
     "static mat4 mat4_(float a) { return mat4(a); }\n"
     "static mat4 mat4_(vec4 a, vec4 b, vec4 c, vec4 d) { return mat4(a, b, c, d); }\n"
     "static mat4 mat4_(float a, float b, float c, float d, float e, float f, float g, float h,\n"
     "                  float i, float j, float k, float l, float m, float n, float o, float p) {\n"
     "  return mat4(vec4(a, b, c, d), vec4(e, f, g, h), vec4(i, j, k, l), vec4(m, n, o, p));\n"
     "}\n"
     "#define dFdx dfdx\n"
     "#define dFdy(x) (dfdy(x) * up_)\n"
     "struct Misc { float flip, height, pad[2]; float scale[16]; };\n";

static NSString *Mgl_Sub(NSString *s, NSString *re, NSString *with) {
    NSRegularExpression *r = [NSRegularExpression
        regularExpressionWithPattern:re
                             options:NSRegularExpressionAnchorsMatchLines | NSRegularExpressionDotMatchesLineSeparators
                               error:NULL];
    return [r stringByReplacingMatchesInString:s options:0 range:NSMakeRange(0, s.length) withTemplate:with];
}
static NSArray<NSArray<NSString *> *> *Mgl_Find(NSString *s, NSString *re) {
    NSMutableArray *out = [NSMutableArray new];
    NSRegularExpression *r = [NSRegularExpression
        regularExpressionWithPattern:re
                             options:NSRegularExpressionAnchorsMatchLines | NSRegularExpressionDotMatchesLineSeparators
                               error:NULL];
    [r enumerateMatchesInString:s options:0 range:NSMakeRange(0, s.length)
                     usingBlock:^(NSTextCheckingResult *m, NSMatchingFlags f, BOOL *stop) {
                         NSMutableArray *a = [NSMutableArray new];
                         for (NSUInteger i = 0; i < m.numberOfRanges; i++) {
                             NSRange x = [m rangeAtIndex:i];
                             [a addObject:x.location == NSNotFound ? @"" : [s substringWithRange:x]];
                         }
                         [out addObject:a];
                     }];
    return out;
}
/* The sources test only whether a name is defined. */
static NSString *Mgl_Preprocess(NSString *s) {
    NSMutableSet *defs = [NSMutableSet new];
    NSMutableString *out = [NSMutableString new];
    bool keep[32] = { true };
    bool taken[32] = { true };
    int depth = 0;
    NSCharacterSet *ws = NSCharacterSet.whitespaceCharacterSet;
    for (NSString *line in [s componentsSeparatedByString:@"\n"]) {
        NSString *t = [line stringByTrimmingCharactersInSet:ws];
        if (![t hasPrefix:@"#"]) {
            if (keep[depth])
                [out appendFormat:@"%@\n", line];
            continue;
        }
        NSArray *w = [t componentsSeparatedByCharactersInSet:ws];
        NSString *d = w[0], *name = w.count > 1 ? w[1] : @"";
        if ([d isEqual:@"#version"] || [d isEqual:@"#extension"])
            continue;
        if ([d isEqual:@"#ifdef"] || [d isEqual:@"#ifndef"]) {
            bool const yes = [defs containsObject:name] == [d isEqual:@"#ifdef"];
            if (depth < 31) {
                depth++;
                keep[depth] = keep[depth - 1] && yes;
                taken[depth] = yes;
            }
        } else if ([d isEqual:@"#else"]) {
            if (depth)
                keep[depth] = keep[depth - 1] && !taken[depth];
        } else if ([d isEqual:@"#endif"]) {
            if (depth)
                depth--;
        } else if ([d isEqual:@"#define"]) {
            if (keep[depth]) {
                [defs addObject:name];
                if (w.count > 2)
                    [out appendFormat:@"%@\n", t];
            }
        } else
            Mgl_Once("shader directive", [d hash]);
    }
    return out;
}
typedef struct {
    char const *glsl, *msl;
    GLenum type;
    int size, align;
} mglType_t;
/* C layouts of a uniform block's members, which Metal and the memcpy in Mgl_Uniform share. */
static mglType_t const *Mgl_Type(NSString *n) {
    static mglType_t const t[] = { { "float", "float", GL_FLOAT, 4, 4 }, { "int", "int", GL_INT, 4, 4 },
        { "bool", "int", GL_BOOL, 4, 4 }, { "vec2", "float2", GL_FLOAT_VEC2, 8, 8 },
        { "ivec2", "int2", GL_INT_VEC2, 8, 8 }, { "vec3", "float3", GL_FLOAT_VEC3, 16, 16 },
        { "vec4", "float4", GL_FLOAT_VEC4, 16, 16 }, { "mat3", "float3x3", GL_FLOAT_MAT3, 48, 16 },
        { "mat4", "float4x4", GL_FLOAT_MAT4, 64, 16 } };
    for (size_t i = 0; i < sizeof(t) / sizeof(*t); i++)
        if (!strcmp(n.UTF8String, t[i].glsl))
            return t + i;
    return NULL;
}
/* The Metal source as its parts grow. Index 0 is the vertex stage, 1 the fragment stage. */
@interface MglSource : NSObject {
  @public
    NSString *text[2], *body[2], *consts[2];
    NSArray *inputs, *varyings; /* each entry is the match, the type and the name */
    NSMutableString *block, *names, *samplers[2], *args[2], *set[2];
    int blockSize;
}
@end
@implementation MglSource
- (instancetype)init {
    if ((self = [super init])) {
        block = [NSMutableString new], names = [NSMutableString new];
        for (int i = 0; i < 2; i++)
            samplers[i] = [NSMutableString new], args[i] = [NSMutableString new], set[i] = [NSMutableString new];
    }
    return self;
}
@end

static NSString *const k_uniform = @"^uniform (?:highp |mediump |lowp )?(\\w+) (\\w+)(?:\\[(\\d+)\\])?;";

/* A stage's functions and constants in Metal's spelling, without its declarations. */
static void Mgl_TranslateBody(MglSource *o, int stage) {
    NSString *s = Mgl_Sub(o->text[stage], @"^(uniform|in|out) [^;\\n]*;\\n", @"");
    if (Mgl_Find(s, stage ? @"\\bvec4 frag\\(" : @"\\bvec4 vert\\(").count)
        s = Mgl_Sub(s, @"void main\\(\\) \\{[^}]*\\}", @"");
    else { /* the editor's sources write main() themselves */
        NSArray *outs = Mgl_Find(o->text[1], @"^out (?:highp )?(\\w+) (\\w+);");
        NSString *out = !stage ? @"gl_Position" : outs.count ? outs[0][2] : @"o_color";
        s = Mgl_Sub(s, @"void main\\(\\) \\{(.*)\\}",
            [NSString stringWithFormat:@"vec4 %s() { vec4 %@; $1 return %@; }", stage ? "frag" : "vert", out, out]);
    }
    NSMutableString *consts = [NSMutableString new];
    for (NSArray *m in Mgl_Find(s, @"^const [^;]*;\\n"))
        [consts appendFormat:@"constant %@", [m[0] substringFromIndex:6]];
    static NSString *const swaps[][2] = {
        { @"^const [^;]*;\\n", @"" },
        { @"\\btexture\\(", @"tex_(" },
        { @"\\bmat([34])\\(", @"mat$1_(" },
        { @"\\bdiscard;", @"discard_fragment();" },
        { @"([(,]\\s*)(?:inout|out) (\\w+) (\\w+)", @"$1thread $2 &$3" },
        { @"([(,]\\s*)in (\\w+) (\\w+)", @"$1$2 $3" },
        /* GLSL compares whole vectors; Metal answers per component. */
        { @"([\\w.]+) == (vec[234]\\([^()]*\\))", @"all($1 == $2)" },
        { @"([\\w.]+) != (vec[234]\\([^()]*\\))", @"any($1 != $2)" },
    };
    for (size_t i = 0; i < sizeof(swaps) / sizeof(*swaps); i++)
        s = Mgl_Sub(s, swaps[i][0], swaps[i][1]);
    o->body[stage] = s, o->consts[stage] = Mgl_Sub(consts, @"\\bmat([34])\\(", @"mat$1_(");
}

/* A sampler is a texture and a sampler argument of the stages that name it. The one the vertex stage reads by texel
 * (the instanced units' matrices) is a plain buffer. */
static bool Mgl_TranslateSampler(MglProgram *p, MglSource *o, mglUniform_t *u, NSString *name) {
    bool const fetch = Mgl_Find(o->body[0], [NSString stringWithFormat:@"texelFetch\\(%@\\b", name]).count > 0;
    NSString *array = u->count > 1 ? [NSString stringWithFormat:@"[%d]", u->count] : @"";
    bool used[2];
    u->type = GL_SAMPLER_2D, u->samplerIndex = p->numSamp;
    for (int i = 0; i < 2; i++) {
        used[i] = Mgl_Find(o->body[i], [NSString stringWithFormat:@"\\b%@\\b", name]).count > 0;
        if (used[i])
            [o->samplers[i] appendFormat:@"  %s %@%@;\n", fetch ? "texels2D" : "sampler2D", name, array];
    }
    for (int k = 0; k < u->count; k++) {
        if (p->numSamp == MGL_SAMPLERS) {
            p->log = @"too many samplers";
            return false;
        }
        int const n = p->numSamp++;
        NSString *at = u->count > 1 ? [NSString stringWithFormat:@"%@[%d]", name, k] : name;
        p->samp[n] = (mglSampler_t){ .vertex = used[0], .fragment = used[1], .texels = fetch };
        if (fetch) {
            [o->args[0] appendFormat:@", constant float4 *texels [[buffer(%d)]]", VB_TEXELS];
            [o->set[0] appendFormat:@"  s.%@.p = texels;\n", at];
            continue;
        }
        for (int i = 0; i < 2; i++)
            if (used[i]) {
                [o->args[i] appendFormat:@", texture2d<float> t%d [[texture(%d)]], sampler s%d [[sampler(%d)]]", n, n, n, n];
                [o->set[i] appendFormat:@"  s.%@.t = t%d; s.%@.s = s%d;\n", at, n, at, n];
            }
    }
    return true;
}

/* The uniforms of both stages share one block. The bone palette has a buffer of its own, uploaded as far as it is
 * used: it is 8 KB, and most models have a few bones. */
static bool Mgl_TranslateUniforms(MglProgram *p, MglSource *o) {
    NSMutableSet *seen = [NSMutableSet new];
    for (NSArray *m in [Mgl_Find(o->text[0], k_uniform) arrayByAddingObjectsFromArray:Mgl_Find(o->text[1], k_uniform)]) {
        NSString *type = m[1], *name = m[2];
        if ([seen containsObject:name])
            continue;
        [seen addObject:name];
        if (p->numUni == MGL_UNIFORMS) {
            p->log = @"too many uniforms";
            return false;
        }
        mglUniform_t *u = &p->uni[p->numUni++];
        *u = (mglUniform_t){ .count = [m[3] length] ? [m[3] intValue] : 1, .samplerIndex = -1 };
        strlcpy(u->name, name.UTF8String, sizeof(u->name));
        if ([type isEqual:@"sampler2D"]) {
            if (!Mgl_TranslateSampler(p, o, u, name))
                return false;
            continue;
        }
        mglType_t const *t = Mgl_Type(type);
        if (!t) {
            p->log = [@"uniform type " stringByAppendingString:type];
            return false;
        }
        u->type = t->type, u->stride = t->size;
        if (t->type == GL_FLOAT_MAT4 && u->count > MGL_BIG && !p->big) {
            u->big = true;
            p->big = calloc(u->count, t->size), p->bigUsed = t->size;
            [o->names appendFormat:@"#define %@ (big_)\n", name];
            continue;
        }
        u->ofs = (o->blockSize + t->align - 1) / t->align * t->align;
        o->blockSize = u->ofs + t->size * u->count;
        [o->block appendFormat:@"  %s %@%@;\n", t->msl, name, u->count > 1 ? [NSString stringWithFormat:@"[%d]", u->count] : @""];
        [o->names appendFormat:@"#define %@ (ub_->%@)\n", name, name];
    }
    p->blockSize = MAX(16, (o->blockSize + 15) / 16 * 16);
    p->block = calloc(1, p->blockSize);
    p->blockDirty = p->bigDirty = true;
    return true;
}

static void Mgl_Members(NSMutableString *out, NSArray *list) {
    for (NSArray *m in list)
        [out appendFormat:@"  %@ %@;\n", m[1], m[2]];
}

/* The two entry points: arguments into the stage's struct, its result out. */
static NSString *Mgl_Entries(MglProgram *p, MglSource *o) {
    NSMutableString *s = [NSMutableString stringWithString:@"struct VI {\n"];
    int next = 0;
    for (NSArray *m in o->inputs) {
        NSNumber *at = p->attribs[m[2]];
        if (!at) {
            while ([p->attribs.allValues containsObject:@(next)])
                next++;
            at = p->attribs[m[2]] = @(next);
        }
        p->attribMask |= 1u << at.intValue;
        [s appendFormat:@"  %@ %@ [[attribute(%@)]];\n", m[1], m[2], at];
    }
    [s appendString:@"};\nstruct VO {\n  float4 pos [[position]];\n"];
    Mgl_Members(s, o->varyings);
    [s appendFormat:@"};\nvertex VO vs(VI in [[stage_in]], constant UB &ub [[buffer(%d)]], constant float4x4 *big [[buffer(%d)]], "
                     "constant Misc &misc [[buffer(%d)]], uint id [[instance_id]]%@) {\n"
                     "  V::S s = {}; s.ub_ = &ub; s.big_ = big; s.gl_InstanceID = id;\n%@",
        VB_UNIFORM, VB_BIG, VB_MISC, o->args[0], o->set[0]];
    /* Metal turns integer attributes into floats only when normalized; Misc.scale makes those whole numbers again. */
    for (NSArray *m in o->inputs) {
        NSNumber *at = p->attribs[m[2]];
        [s appendFormat:@"  s.%@ = misc.scale[%@] == 1.0 ? in.%@ : round(in.%@ * misc.scale[%@]);\n", m[2], at, m[2], m[2], at];
    }
    [s appendString:@"  VO o; o.pos = s.vert(); o.pos.y *= misc.flip; o.pos.z = (o.pos.z + o.pos.w) * 0.5;\n"];
    for (NSArray *m in o->varyings)
        [s appendFormat:@"  o.%@ = s.%@;\n", m[2], m[2]];
    [s appendFormat:@"  return o;\n}\nfragment float4 fs(VO in [[stage_in]], constant UB &ub [[buffer(%d)]], "
                     "constant Misc &misc [[buffer(%d)]]%@) {\n"
                     "  F::S s = {}; s.ub_ = &ub; s.gl_FragCoord = in.pos; s.up_ = -misc.flip;\n"
                     "  if (misc.flip > 0.0) s.gl_FragCoord.y = misc.height - in.pos.y;\n%@",
        VB_UNIFORM, VB_MISC, o->args[1], o->set[1]];
    for (NSArray *m in o->varyings)
        [s appendFormat:@"  s.%@ = in.%@;\n", m[2], m[2]];
    [s appendString:@"  return s.frag();\n}\n"];
    return s;
}

/* Compiles a program's two stages. OWW_METAL_DUMP names a folder that keeps every Metal source written. */
bool Mgl_Translate(MglProgram *p) {
    MglSource *o = [MglSource new];
    o->text[0] = Mgl_Preprocess(p->vs->source), o->text[1] = Mgl_Preprocess(p->fs->source);
    o->inputs = Mgl_Find(o->text[0], @"^in (?:highp )?(\\w+) (\\w+);");
    o->varyings = Mgl_Find(o->text[0], @"^out (?:highp )?(\\w+) (\\w+);");
    Mgl_TranslateBody(o, 0), Mgl_TranslateBody(o, 1);
    if (!Mgl_TranslateUniforms(p, o))
        return false;
    NSMutableString *s = [NSMutableString stringWithFormat:@"%@struct UB {\n%@};\n%@", k_prelude,
        o->blockSize ? o->block : @"  float unused;\n", o->names];
    for (int i = 0; i < 2; i++) {
        [s appendFormat:@"namespace %s {\n%@struct S {\n  constant UB *ub_; constant float4x4 *big_;\n%@", i ? "F" : "V",
            o->consts[i], o->samplers[i]];
        if (!i)
            Mgl_Members(s, o->inputs);
        Mgl_Members(s, o->varyings);
        [s appendFormat:@"  %s\n%@};\n}\n", i ? "float4 gl_FragCoord; float up_;" : "int gl_InstanceID;", o->body[i]];
    }
    [s appendString:Mgl_Entries(p, o)];
    NSError *e = nil;
    id<MTLLibrary> lib = [mgl.dev newLibraryWithSource:s options:[MTLCompileOptions new] error:&e];
    char const *dump = getenv("OWW_METAL_DUMP");
    if (dump || !lib) {
        static int n;
        NSString *f = [NSString stringWithFormat:@"%s/shader%d.metal", dump ? dump : NSTemporaryDirectory().UTF8String, n++];
        [s writeToFile:f atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        if (!lib)
            fprintf(stderr, "Metal: shader source kept in %s\n", f.UTF8String);
    }
    p->log = lib ? nil : e.localizedDescription;
    p->vf = [lib newFunctionWithName:@"vs"], p->ff = [lib newFunctionWithName:@"fs"];
    return p->vf && p->ff;
}
