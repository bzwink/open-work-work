/* Programs for model layers with maps of their own (modelState_t.materialMaps). Asking in the shared programs whether a
 * layer has them made every classic model 1 to 3 % slower to draw. The same three kinds as without maps, each compiled
 * when a layer first needs it. */
enum { MAPS_FULL, MAPS_CLASSIC, MAPS_FIRES, MAPS_KINDS };
static shaderProg_t maps_shaders[2][MAPS_KINDS]; /* by instancing */

static shaderProg_t *R_SelectMapsShader(shaderProg_t *prog, void const *state) {
    if (prog != &model_shader.prog && prog != &instanced_shader.prog) return NULL;
    modelState_t const *s = state;
    if (!s->materialMaps) return NULL;
    bool const instancing = prog == &instanced_shader.prog;
    int const kind = s->scene.mode != LIGHTING_ENHANCED && s->shadowMode == BZ_SHADOW_NONE ? MAPS_CLASSIC :
        R_LightsCastShadows(s->lights, s->lightCount) ? MAPS_FIRES : MAPS_FULL;
    shaderProg_t *maps = &maps_shaders[instancing][kind];
    if (!maps->progid) {
        static modelState_t units;
        R_LoadShaderState(&(shaderLoad_t){ .desc = &sd_model_maps, .prog = maps, .state = &units,
            .defines = kind == MAPS_FIRES ? R_FireShaderDefines(instancing) :
                R_ShaderDefinesVariant(instancing, kind == MAPS_CLASSIC), .state_size = sizeof(units) });
    }
    return maps;
}
