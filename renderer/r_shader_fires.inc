/* Programs for draws a shadow casting fire reaches (r_fire_shadows). Reading its shadows in the shared programs cost
 * every pixel, also with the setting off. */
static shaderProg_t default_shader_fires;
static shaderProg_t model_shader_fires;
static shaderProg_t instanced_shader_fires;

static cstring_t R_FireShaderDefines(bool instancing) {
    R_ShaderDefines(instancing);
    strlcat(shader_defines_buf, "#define BZ_LOCAL_SHADOWS 1\n", sizeof(shader_defines_buf));
    return shader_defines_buf;
}

static bool R_LightsCastShadows(mat4_t const *lights, int count) {
    FOR_LOOP(i, count) if (lights[i].v[3] == R_MODEL_LIGHT_OMNI && lights[i].v[4] > 0.5f) return true;
    return false;
}

static shaderProg_t *R_SelectFireShader(shaderProg_t *prog, void const *state) {
    if (prog == &tr.shader_default.prog) {
        defaultState_t const *s = state;
        if (!R_LightsCastShadows(s->lights, s->lightCount)) return prog;
        if (!default_shader_fires.progid) {
            static defaultState_t units;
            R_LoadShaderState(&(shaderLoad_t){ .desc = &sd_default, .defines = R_FireShaderDefines(false),
                .prog = &default_shader_fires, .state = &units, .state_size = sizeof(units) });
        }
        return &default_shader_fires;
    }
    if (prog == &model_shader.prog || prog == &instanced_shader.prog) {
        modelState_t const *s = state;
        bool const instancing = prog == &instanced_shader.prog;
        shaderProg_t *fires = instancing ? &instanced_shader_fires : &model_shader_fires;
        if (!R_LightsCastShadows(s->lights, s->lightCount)) return prog;
        if (!fires->progid) {
            static modelState_t units;
            R_LoadShaderState(&(shaderLoad_t){ .desc = &sd_model, .defines = R_FireShaderDefines(instancing),
                .prog = fires, .state = &units, .state_size = sizeof(units) });
        }
        return fires;
    }
    return prog;
}
