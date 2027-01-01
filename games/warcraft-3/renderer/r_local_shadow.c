/* Shadows cast by the strongest fires, spells and torches in view (r_fire_shadows). Each one's light looks straight
 * down with a very wide view: on level ground its depth texels are then evenly spread, and one picture covers all the
 * light reaches. The lights share one texture, BZ_LOCAL_SHADOW_LIGHTS tiles; the shader side is enh_local_shadow. */
#include "renderer/r_shader.h"
#include "mdx/r_mdx.h"
#include "w3m/r_war3map.h"

#define LOCAL_FADE_SECONDS 0.25f // a light that enters or leaves the strongest fades its shadows, they never pop
#define LOCAL_SAME_LIGHT 128.0f // world units; how far one light moves between frames at most
#define LOCAL_KEEP 1.5f // score of a light that casts already, so two equal fires do not take turns
#define LOCAL_NEAR_VIEW 800.0f // world units from the view's centre where a light counts half
#define LOCAL_ATTACHED 128.0f // world units; what a model's attachments stand out of its bounds
#define LOCAL_SOURCE 56.0f // world units; what stands this near a light is its source and casts nothing

static struct {
    struct { vec3_t pos; float strength, reach; bool used; } slot[BZ_LOCAL_SHADOW_LIGHTS];
    GLuint fbo, depth;
    uint32_t time;
    bool refused;
} local;

static bool R_LocalShadowTarget(void) {
    GLenum const none = GL_NONE;
    int const size = BZ_LOCAL_SHADOW_SIZE * 2;
    if (local.fbo || local.refused) return !local.refused;
    R_Call(glGenTextures, 1, &local.depth);
    R_BindGLTexture(GL_TEXTURE_2D, local.depth);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    R_Call(glTexImage2D, GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    R_Call(glGenFramebuffers, 1, &local.fbo);
    R_Call(glBindFramebuffer, GL_FRAMEBUFFER, local.fbo);
    R_Call(glFramebufferTexture2D, GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, local.depth, 0);
    R_Call(glDrawBuffers, 1, &none);
    R_Call(glReadBuffer, GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "Fire shadows: depth target refused; drawing without them\n");
        R_ShutdownLocalShadows();
        local.refused = true;
    }
    return !local.refused;
}

void R_ShutdownLocalShadows(void) {
    if (local.fbo) R_Call(glDeleteFramebuffers, 1, &local.fbo);
    if (local.depth) R_DeleteGLTextures(1, &local.depth);
    memset(&local, 0, sizeof(local));
}

/* Hand the tiles to the strongest lights near the view's centre. A tile follows its light from frame to frame. */
static void R_PickLocalShadows(rModelLight_t *lights, int count) {
    float score[MDLX_SCENE_LIGHTS_MAX];
    int owner[MDLX_SCENE_LIGHTS_MAX], best[BZ_LOCAL_SHADOW_LIGHTS];
    float const step = MIN((uint32_t)(tr.viewDef.time - local.time), 100u) * 0.001f / LOCAL_FADE_SECONDS;
    local.time = tr.viewDef.time;
    FOR_LOOP(i, count) {
        float const x = lights[i].pos.x - tr.viewDef.target.x, y = lights[i].pos.y - tr.viewDef.target.y;
        score[i] = lights[i].intensity * lights[i].atten_start / (1.0f + (x * x + y * y) / (LOCAL_NEAR_VIEW * LOCAL_NEAR_VIEW));
        owner[i] = -1;
    }
    FOR_LOOP(s, BZ_LOCAL_SHADOW_LIGHTS) {
        int found = -1;
        float least = LOCAL_SAME_LIGHT;
        if (!local.slot[s].used) continue;
        FOR_LOOP(i, count) {
            float const d = Vector3_distance(&lights[i].pos, &local.slot[s].pos);
            if (owner[i] < 0 && d < least) least = d, found = i;
        }
        if (found < 0) { local.slot[s].used = false; continue; }
        owner[found] = s, score[found] *= LOCAL_KEEP;
        local.slot[s].pos = lights[found].pos;
    }
    bool chosen[MDLX_SCENE_LIGHTS_MAX] = { 0 };
    FOR_LOOP(b, BZ_LOCAL_SHADOW_LIGHTS) {
        best[b] = -1;
        FOR_LOOP(i, count) if (!chosen[i] && (best[b] < 0 || score[i] > score[best[b]])) best[b] = i;
        if (best[b] >= 0) chosen[best[b]] = true;
    }
    FOR_LOOP(i, count) {
        if (owner[i] < 0) continue;
        float *strength = &local.slot[owner[i]].strength;
        *strength = MAX(0.0f, MIN(1.0f, *strength + (chosen[i] ? step : -step)));
        if (!chosen[i] && *strength <= 0.0f) local.slot[owner[i]].used = false, owner[i] = -1;
    }
    FOR_LOOP(b, BZ_LOCAL_SHADOW_LIGHTS) {
        if (best[b] < 0 || owner[best[b]] >= 0) continue;
        FOR_LOOP(s, BZ_LOCAL_SHADOW_LIGHTS) if (!local.slot[s].used) {
            local.slot[s].used = true, local.slot[s].strength = 0.0f, local.slot[s].pos = lights[best[b]].pos;
            owner[best[b]] = s;
            break;
        }
    }
    FOR_LOOP(i, count) if (owner[i] >= 0) {
        lights[i].shadow = (float)(owner[i] + 1);
        lights[i].shadow_strength = local.slot[owner[i]].strength;
        local.slot[owner[i]].reach = R_OmniLightReachRadius(&lights[i], MDLX_TERRAIN_LIGHT_SHARE);
    }
}

/* Straight down from the light, x and y as in the world: clip w is the height under the light. */
mat4_t R_LocalShadowMatrix(vec3_t const *at) {
    float const n = BZ_LOCAL_SHADOW_NEAR, f = BZ_LOCAL_SHADOW_FAR, t = BZ_LOCAL_SHADOW_REACH;
    float const a = (f + n) / (f - n), b = -2.0f * f * n / (f - n);
    return (mat4_t){ .v = { 1.0f / t, 0, 0, 0,  0, 1.0f / t, 0, 0,  0, 0, -a, -1.0f,
                            -at->x / t, -at->y / t, a * at->z + b, at->z } };
}

bool R_LocalShadowSource(renderEntity_t const *entity) {
    float const x = entity->origin.x - tr.local_caster.x, y = entity->origin.y - tr.local_caster.y;
    float const reach = MAX(entity->radius, LOCAL_SOURCE);
    return tr.local_casting && x * x + y * y < reach * reach;
}

/* Beyond the light's reach, where a shadow of it cannot be seen. */
bool R_LocalShadowMisses(renderEntity_t const *entity) {
    if (!tr.local_casting || !entity->model || entity->model->modeltype != ID_MDLX || !entity->model->mdx) return false;
    box3_t const *box = &entity->model->mdx->bounds.box;
    float const wide = MAX(MAX(fabsf(box->min.x), fabsf(box->max.x)), MAX(fabsf(box->min.y), fabsf(box->max.y)));
    float const x = entity->origin.x - tr.local_caster.x, y = entity->origin.y - tr.local_caster.y;
    float const reach = tr.local_reach + wide * 1.5f * MAX(entity->scale, 1.0f) + LOCAL_ATTACHED;
    return x * x + y * y > reach * reach;
}

void R_W3CollectSceneLightsEarly(void); /* r_game.c */

/* After the sun's shadow map, whose open pose caches these casters reuse, and before anything is drawn. */
void R_RenderLocalShadows(void) {
    frustum3_t const camera = tr.viewDef.frustum;
    mat4_t const sun = tr.viewDef.lightMatrix;
    int count;
    if (!tr.shadow_ready || tr.scene.mode != LIGHTING_ENHANCED || !atoi(ri.CvarString("r_fire_shadows", "0"))) return;
    R_W3CollectSceneLightsEarly();
    rModelLight_t *lights = MDLX_SceneLights(&count);
    if (count && !R_LocalShadowTarget()) return;
    R_PickLocalShadows(lights, count);
    if (!count) return;
    R_ActiveTexture(GL_TEXTURE0 + BZ_LOCAL_SHADOW_UNIT);
    R_BindGLTexture(GL_TEXTURE_2D, tr.texture[TEX_WHITE]->texid);
    R_ActiveTexture(GL_TEXTURE0);
    tr.render_phase = RENDER_PHASE_LIGHTS;
    R_Call(glEnable, GL_CULL_FACE);
    R_Call(glEnable, GL_DEPTH_TEST);
    R_Call(glDepthMask, GL_TRUE);
    R_Call(glDepthFunc, GL_LEQUAL);
    R_Call(glBindFramebuffer, GL_FRAMEBUFFER, local.fbo);
    R_Call(glDisable, GL_SCISSOR_TEST);
    R_Call(glClear, GL_DEPTH_BUFFER_BIT);
    R_Call(glEnable, GL_SCISSOR_TEST);
    R_Call(glEnable, GL_POLYGON_OFFSET_FILL);
    R_Call(glPolygonOffset, 1.0f, 2.0f);
    tr.local_casting = true;
    FOR_LOOP(s, BZ_LOCAL_SHADOW_LIGHTS) {
        int const x = (s & 1) * BZ_LOCAL_SHADOW_SIZE, y = (s >> 1) * BZ_LOCAL_SHADOW_SIZE;
        if (!local.slot[s].used || local.slot[s].strength <= 0.0f) continue;
        tr.local_caster = local.slot[s].pos;
        tr.local_reach = local.slot[s].reach;
        tr.viewDef.lightMatrix = R_LocalShadowMatrix(&local.slot[s].pos);
        Frustum_Calculate(&tr.viewDef.lightMatrix, &tr.viewDef.frustum);
        R_Call(glViewport, x, y, BZ_LOCAL_SHADOW_SIZE, BZ_LOCAL_SHADOW_SIZE);
        R_Call(glScissor, x, y, BZ_LOCAL_SHADOW_SIZE, BZ_LOCAL_SHADOW_SIZE);
        R_DrawEntities();
    }
    tr.local_casting = false;
    R_Call(glDisable, GL_POLYGON_OFFSET_FILL);
    R_Call(glPolygonOffset, 0.0f, 0.0f);
    tr.viewDef.lightMatrix = sun;
    tr.viewDef.frustum = camera;
    tr.render_phase = RENDER_PHASE_SOLID;
    R_ActiveTexture(GL_TEXTURE0 + BZ_LOCAL_SHADOW_UNIT);
    R_BindGLTexture(GL_TEXTURE_2D, local.depth);
    R_ActiveTexture(GL_TEXTURE0);
}
