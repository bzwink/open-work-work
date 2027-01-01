/* Private to r_post.c. Two effects on the offscreen 3D view (R_BeginScaledView): contact shading (r_contact_shading),
 * between the solid and the blended draws, so water, fire and smoke are not darkened, and a glow around bright things
 * (r_bloom), on the finished view. Both draw onto the view with a blend, so neither needs a copy of it. */
#define SHADER_TYPE postState_t

/* Ambient occlusion from the view's depth. World positions come back through the inverse view projection; the normal
 * takes the nearer neighbour on each axis, which keeps it right at outlines. r is the light left, g the eye depth. */
static shader_desc_t const sd_post_contact = R_POST_DESC("post_contact",
    "const int CONTACT_TAPS = 12;\n"
    "const float CONTACT_RADIUS = 85.0;\n" /* world units; about a footman's height */
    "const float CONTACT_BIAS = 3.0;\n" /* world units; ground unevenness that casts nothing */
    "const float CONTACT_STRENGTH = 2.0;\n"
    "const float CONTACT_LEAST = 0.45;\n" /* light left in the deepest corner */
    /* The shade is half the view's size, so its pixels sit on the edge between two depth texels: rounding took either
     * row, and bands of flat ground got a slope and a shade. Read a texel at its middle. */
    "vec4 contact_at(vec2 at) {\n"
    "  vec2 uv = (floor(at / u_texel) + 0.5) * u_texel;\n"
    "  vec4 p = u_inverse * vec4(vec3(uv, texture(u_texture, uv).r) * 2.0 - 1.0, 1.0);\n"
    "  return vec4(p.xyz / p.w, 1.0 / p.w);\n"
    "}\n"
    "vec3 contact_near(vec3 a, vec3 b) { return dot(a, a) < dot(b, b) ? a : b; }\n"
    "vec4 frag() {\n"
    "  vec2 uv = (floor(v_texcoord / u_texel) + 0.5) * u_texel;\n"
    "  if (texture(u_texture, uv).r >= 1.0) return vec4(1.0, 0.0, 0.0, 1.0);\n"
    "  vec4 c = contact_at(uv);\n"
    "  vec3 dx = contact_near(contact_at(uv + vec2(u_texel.x, 0.0)).xyz - c.xyz, c.xyz - contact_at(uv - vec2(u_texel.x, 0.0)).xyz);\n"
    "  vec3 dy = contact_near(contact_at(uv + vec2(0.0, u_texel.y)).xyz - c.xyz, c.xyz - contact_at(uv - vec2(0.0, u_texel.y)).xyz);\n"
    "  vec3 n = normalize(cross(dx, dy) + vec3(0.0, 0.0, 0.000001));\n"
    "  vec2 reach = u_view * CONTACT_RADIUS / max(c.w, 1.0);\n"
    "  float turn = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "  float sum = 0.0;\n"
    "  for (int i = 0; i < CONTACT_TAPS; ++i) {\n"
    "    float far = (float(i) + 0.5) / float(CONTACT_TAPS);\n"
    "    float angle = turn + float(i) * 2.3999632;\n"
    "    vec3 v = contact_at(uv + vec2(cos(angle), sin(angle)) * far * reach).xyz - c.xyz;\n"
    "    float d2 = dot(v, v);\n"
    "    float close = max(1.0 - d2 / (CONTACT_RADIUS * CONTACT_RADIUS), 0.0);\n"
    "    sum += close * max(dot(v, n) - CONTACT_BIAS, 0.0) / sqrt(d2 + 1.0);\n"
    "  }\n"
    "  float left = max(1.0 - CONTACT_STRENGTH * 2.0 * sum / float(CONTACT_TAPS), CONTACT_LEAST);\n"
    /* Haze and the fog of war cover the ground: shading over them showed cliffs nobody had explored. */
    "  float seen = texture(u_sceneTex, (u_fogMatrix * vec4(c.xyz, 1.0)).xy).r;\n"
    "  float clear = u_haze.y > u_haze.x ? clamp((u_haze.y - c.w) / (u_haze.y - u_haze.x), 0.0, 1.0) : 1.0;\n"
    "  left = mix(1.0, left, seen * clear);\n"
    "  return vec4(left, c.w, 0.0, 1.0);\n"
    "}\n");

/* The taps turn from pixel to pixel; a 4x4 mean over the same surface takes the grain out. */
static shader_desc_t const sd_post_contact_blur = R_POST_DESC("post_contact_blur",
    "vec4 frag() {\n"
    "  vec2 own = texture(u_texture, v_texcoord).rg;\n"
    "  float sum = 0.0, weight = 0.0;\n"
    "  for (int y = -2; y < 2; ++y) for (int x = -2; x < 2; ++x) {\n"
    "    vec2 t = texture(u_texture, v_texcoord + (vec2(float(x), float(y)) + 0.5) * u_texel).rg;\n"
    "    float w = max(1.0 - abs(t.g - own.g) / 40.0, 0.001);\n"
    "    sum += t.r * w;\n"
    "    weight += w;\n"
    "  }\n"
    "  float left = sum / weight;\n"
    "  return vec4(left, left, left, 1.0);\n"
    "}\n");

/* What is bright enough to glow, at half size; each further level halves again, and the way back adds them up. */
static shader_desc_t const sd_post_bright = R_POST_DESC("post_bright",
    "const vec2 BRIGHT = vec2(0.7, 1.2);\n" /* display; nothing glows under the first, all of it over the second */
    "const float BRIGHT_PALE = 0.15;\n" /* share left to white: lit stone and snow are not fire */
    "const float BRIGHT_MOST = 4.0;\n" /* one spark must not flood the screen */
    "vec3 bright(vec2 off) {\n"
    "  vec3 c = min(texture(u_texture, v_texcoord + off * u_texel).rgb, vec3(BRIGHT_MOST));\n"
    "  float most = max(c.r, max(c.g, c.b)), least = min(c.r, min(c.g, c.b));\n"
    "  float strong = mix(BRIGHT_PALE, 1.0, smoothstep(0.2, 0.7, (most - least) / max(most, 0.001)));\n"
    "  return c * strong * smoothstep(BRIGHT.x, BRIGHT.y, most);\n"
    "}\n"
    "vec4 frag() {\n"
    "  return vec4(0.25 * (bright(vec2(-1.0, -1.0)) + bright(vec2(1.0, -1.0)) + bright(vec2(-1.0, 1.0)) + bright(vec2(1.0, 1.0))), 1.0);\n"
    "}\n");
static shader_desc_t const sd_post_shrink = R_POST_DESC("post_shrink",
    "vec3 tap(float x, float y) { return texture(u_texture, v_texcoord + vec2(x, y) * u_texel).rgb; }\n"
    "vec4 frag() {\n"
    "  vec3 c = tap(0.0, 0.0) * 4.0 + tap(-1.0, -1.0) + tap(1.0, -1.0) + tap(-1.0, 1.0) + tap(1.0, 1.0);\n"
    "  return vec4(c / 8.0, 1.0);\n"
    "}\n");
static shader_desc_t const sd_post_spread = R_POST_DESC("post_spread",
    "vec3 tap(float x, float y) { return texture(u_texture, v_texcoord + vec2(x, y) * u_texel).rgb; }\n"
    "vec4 frag() {\n"
    "  vec3 c = tap(-1.0, 0.0) + tap(1.0, 0.0) + tap(0.0, -1.0) + tap(0.0, 1.0);\n"
    "  c += 2.0 * (tap(-0.5, -0.5) + tap(0.5, -0.5) + tap(-0.5, 0.5) + tap(0.5, 0.5));\n"
    "  return vec4(c / 12.0 * u_sharpness, 1.0);\n"
    "}\n");
#undef SHADER_TYPE

#define R_BLOOM_LEVELS 6 // halvings; the widest reaches about a fifth of the screen's height
#define R_BLOOM_SPREAD 1.25f // share a wider level adds to the next narrower one
#define R_BLOOM_GAIN 0.11f // share of the sum laid over the view at r_bloom 100

static struct {
    postProg_t contact, blur, bright, shrink, spread;
    postTarget_t shade[2], level[R_BLOOM_LEVELS];
    bool loaded, failed;
} post_scene;

static bool R_PostSceneLoad(void) {
    struct { shader_desc_t const *desc; postProg_t *prog; } const progs[] = {
        { &sd_post_contact, &post_scene.contact }, { &sd_post_contact_blur, &post_scene.blur },
        { &sd_post_bright, &post_scene.bright }, { &sd_post_shrink, &post_scene.shrink }, { &sd_post_spread, &post_scene.spread },
    };
    if (post_scene.loaded || post_scene.failed) return post_scene.loaded;
    FOR_LOOP(i, sizeof(progs) / sizeof(*progs)) {
        R_LoadShader(progs[i].desc, R_ShaderDefines(false), progs[i].prog);
        if (!progs[i].prog->prog.progid) {
            fprintf(stderr, "Post: %s did not compile; no glow or contact shading\n", progs[i].desc->Name);
            post_scene.failed = true;
            return false;
        }
    }
    return post_scene.loaded = true;
}

bool R_PostContactWanted(void) { return R_PostCvar("r_contact_shading", "0") > 0; }
static bool R_PostBloomWanted(void) { return R_PostCvar("r_bloom", "0") > 0; }

static void R_PostInto(postTarget_t const *target, postProg_t *prog, GLuint src, size2_t size) {
    R_Call(glBindFramebuffer, GL_FRAMEBUFFER, target->fbo);
    R_Call(glViewport, 0, 0, target->size.width, target->size.height);
    R_PostDraw(prog, src, size);
}

/* Over the bound view, by the blend given. */
static void R_PostOver(postSceneView_t const *view, postProg_t *prog, postTarget_t const *src, GLenum from, GLenum to) {
    R_Call(glBindFramebuffer, GL_FRAMEBUFFER, view->fbo);
    R_Call(glViewport, 0, 0, view->size.width, view->size.height);
    post_blend[0] = from, post_blend[1] = to;
    R_PostDraw(prog, src->tex, src->size);
    post_blend[0] = GL_ONE, post_blend[1] = GL_ZERO;
}

void R_PostContact(postSceneView_t const *view, viewDef_t const *def) {
    size2_t const half = { (view->size.width + 1) / 2, (view->size.height + 1) / 2 };
    float const *m = def->viewProjectionMatrix.v;
    vec4_t const haze = R_SceneFogParams(def);
    postState_t *state = &post_scene.contact.state;
    if (!R_PostContactWanted() || !R_PostSceneLoad()) return;
    if (!R_PostTarget(&post_scene.shade[0], half, true) || !R_PostTarget(&post_scene.shade[1], half, false)) return;
    Matrix4_inverse(&def->viewProjectionMatrix, &state->inverse);
    state->fogMatrix = def->textureMatrix;
    state->haze = def->fogEnable ? (vec2_t){ haze.x, haze.y } : (vec2_t){ 0, 0 };
    state->view = (vec2_t){ 0.5f * sqrtf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]),
                            0.5f * sqrtf(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]) };
    R_Call(glDisable, GL_SCISSOR_TEST);
    R_ActiveTexture(GL_TEXTURE1); /* sceneTex */
    R_BindGLTexture(GL_TEXTURE_2D, R_GetFogOfWarTexture());
    R_PostInto(&post_scene.shade[0], &post_scene.contact, view->depth, view->size);
    R_PostInto(&post_scene.shade[1], &post_scene.blur, post_scene.shade[0].tex, half);
    if (!R_PostLoad()) return;
    R_PostOver(view, &post.copy, &post_scene.shade[1], GL_ZERO, GL_SRC_COLOR);
}

void R_PostBloom(postSceneView_t const *view) {
    size2_t size = view->size;
    GLuint src = view->color;
    postTarget_t *level = post_scene.level;
    if (!R_PostBloomWanted() || !R_PostSceneLoad()) return;
    R_Call(glDisable, GL_SCISSOR_TEST);
    FOR_LOOP(i, R_BLOOM_LEVELS) {
        size2_t const next = { MAX(1, (size.width + 1) / 2), MAX(1, (size.height + 1) / 2) };
        if (!R_PostTarget(&level[i], next, true)) return;
        R_PostInto(&level[i], i ? &post_scene.shrink : &post_scene.bright, src, size);
        src = level[i].tex, size = next;
    }
    post_scene.spread.state.sharpness = R_BLOOM_SPREAD;
    for (int i = R_BLOOM_LEVELS - 1; i > 0; i--)
        R_PostOver(&(postSceneView_t){ .fbo = level[i - 1].fbo, .size = level[i - 1].size }, &post_scene.spread, &level[i], GL_ONE, GL_ONE);
    post_scene.spread.state.sharpness = R_BLOOM_GAIN * MIN(200, R_PostCvar("r_bloom", "0")) / 100.0f;
    R_PostOver(view, &post_scene.spread, &level[0], GL_ONE, GL_ONE);
}

static void R_PostSceneShutdown(void) {
    postProg_t *const progs[] = { &post_scene.contact, &post_scene.blur, &post_scene.bright, &post_scene.shrink, &post_scene.spread };
    FOR_LOOP(i, 2) R_PostReleaseTarget(&post_scene.shade[i]);
    FOR_LOOP(i, R_BLOOM_LEVELS) R_PostReleaseTarget(&post_scene.level[i]);
    if (post_scene.loaded) FOR_LOOP(i, sizeof(progs) / sizeof(*progs)) R_DeleteShader(&progs[i]->prog);
    memset(&post_scene, 0, sizeof(post_scene));
}
