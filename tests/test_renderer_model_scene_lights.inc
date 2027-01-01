/* #1421: 1.29.2 lights a model with the omni lights of the models beside it: Sheep Tag's crates glow warm at night next
 * to the lightning bolts and torches. A model takes, after its own lights, the last world view's lights that light it
 * by MDLX_MODEL_LIGHT_SHARE or more. We lit each model by the day/night light and its own light nodes only. */
static uint32_t rmsl_draw(mdxModel_t const *mdx, float x) {
    mat4_t transform;
    renderEntity_t const entity = { .number = 1, .scale = 1.0f };
    mdxEntityDraw_t const draw = { .scene = &entity, .entity = &entity, .model = mdx, .transform = &transform };
    modelProg_t shader = { 0 };
    Matrix4_identity(&transform);
    Matrix4_translate(&transform, &(vec3_t){ x, 0.0f, 0.0f });
    MDLX_SetLighting(&shader, &draw);
    return shader.state.lightCount;
}

TEST(renderer_model, models_take_the_scene_lights_that_reach_them) {
    struct render_globals saved = tr;
    mdxLight_t light = { .type = MODELLIGHTTYPE_OMNI, .AttenuationStart = 80.0f, .AttenuationEnd = 200.0f,
                         .Color = { 1.0f, 1.0f, 1.0f }, .Intensity = 30.0f };
    mdxModel_t bolt = { .lights = &light }, crate = { 0 };
    mat4_t near, far;

    tr.render_phase = RENDER_PHASE_SOLID;
    tr.viewDef.rdflags = 0;
    tr.viewDef.entityLight = (environLight_t){ 0 };
    tr.viewDef.terrainLight = (environLight_t){ .dir = { 0.0f, 0.0f, 1.0f }, .color = { 1.0f, 1.0f, 1.0f },
                                                .intensity = 1.0f, .type = R_MODEL_LIGHT_DIRECT, .valid = true };
    MDLX_SceneLightsBegin();
    rmsl_draw(&bolt, 0.0f);
    MDLX_SceneLightsBegin();
    /* 0.39 * 30 * 80^2 / d^2: all of it at 200 units, 0.003 at 5000, under the 0.02 a light needs. */
    T_EQ(rmsl_draw(&crate, 200.0f), 2u); /* the day/night light and the bolt's */
    T_EQ(rmsl_draw(&crate, 5000.0f), 1u);
    T_EQ(rmsl_draw(&bolt, 0.0f), 2u); /* its own light, not again from the scene */
    Matrix4_identity(&near);
    Matrix4_translate(&near, &(vec3_t){ 200.0f, 0.0f, 0.0f });
    Matrix4_identity(&far);
    Matrix4_translate(&far, &(vec3_t){ 5000.0f, 0.0f, 0.0f });
    T_ASSERT(MDLX_SceneLightSet(&near) != 0);
    T_EQ(MDLX_SceneLightSet(&far), 0u);
    tr = saved;
}

/* An instanced batch near several fires is lit by the very lights a model drawn alone there takes. */
TEST(renderer_model, a_light_set_holds_the_lights_a_lone_model_takes) {
    struct render_globals saved = tr;
    mdxModel_t crate = { 0 };
    mat4_t at;
    tr.render_phase = RENDER_PHASE_SOLID;
    tr.viewDef.rdflags = 0;
    tr.viewDef.entityLight = (environLight_t){ 0 };
    tr.viewDef.terrainLight = (environLight_t){ .dir = { 0.0f, 0.0f, 1.0f }, .color = { 1.0f, 1.0f, 1.0f },
                                                .intensity = 1.0f, .type = R_MODEL_LIGHT_DIRECT, .valid = true };
    MDLX_SceneLightsBeginView();
    FOR_LOOP(i, 12) MDLX_SceneLightsAdd(&MAKE(rModelLight_t, .type = R_MODEL_LIGHT_OMNI, .intensity = 30.0f,
        .atten_start = 80.0f, .color = { 1.0f, 0.5f, 0.1f }, .pos = { 100.0f * (float)i, 40.0f, 60.0f }), 1);
    for (float x = -400.0f; x < 3000.0f; x += 170.0f) {
        renderEntity_t const entity = { .number = 1, .scale = 1.0f };
        mdxEntityDraw_t const draw = { .scene = &entity, .entity = &entity, .model = &crate, .transform = &at };
        modelProg_t alone = { 0 }, batch = { 0 };
        Matrix4_identity(&at);
        Matrix4_translate(&at, &(vec3_t){ x, 0.0f, 0.0f });
        MDLX_SetLighting(&alone, &draw);
        MDLX_SetLightSet(&batch, MDLX_SceneLightSet(&at));
        T_EQ(batch.state.lightCount, alone.state.lightCount);
        FOR_LOOP(i, alone.state.lightCount) {
            int k = 0;
            while (k < batch.state.lightCount && memcmp(&alone.state.lights[i], &batch.state.lights[k], sizeof(mat4_t))) k++;
            T_ASSERT(k < batch.state.lightCount);
        }
    }
    MDLX_SceneLightsBegin();
    tr = saved;
}

/* Spray and wakes are additive like fire, but water gives no light. */
TEST(renderer_model, water_is_told_from_fire_by_the_names_of_the_stock_files) {
    static struct { char const *model, *texture; bool water; } const cases[] = {
        { "Waterfall", "ReplaceableTextures\\Water\\Water00.blp", true },
        { "City_Fountain", "Textures\\CityStructures.blp", true },
        { "Cliff_WaTeRfAlL_A", "Textures\\Mist.blp", true },
        { "Shoreline0", "Textures\\ShorelineParticleXY.blp", true },
        { "HumanDestroyerShip", "Textures\\WaterWake3.blp", true },
        { "Boat", "Textures\\WhiteFoAm.blp", true },
        { "Boat", "ReplaceableTextures\\WATER\\water01.blp", true },
        { "Boat", "Textures\\WaterWak.blp", false },
        { "HumanDestroyerShip", "Textures\\Dust5A.blp", false },
        { "TownBurningFireEmitter", "Textures\\Clouds8x8.blp", false },
        { "WaterElementalMissile", "Textures\\WaterBlobs1.blp", false }, /* a spell */
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(*cases)) {
        mdxTexture_t texture = { 0 };
        mdxParticleEmitter_t emitter = { .TextureID = 0 };
        mdxModel_t model = { .emitters = &emitter, .textures = &texture, .num_textures = 1 };
        snprintf(texture.path, sizeof(texture.path), "%s", cases[i].texture);
        snprintf(model.info.name, sizeof(model.info.name), "%s", cases[i].model);
        MDLX_PrepareInstancing(&model);
        T_EQ(emitter.water, cases[i].water);
    }
}

TEST(renderer_model, a_full_model_name_does_not_match_the_animation_filename) {
    mdxParticleEmitter_t emitter = { 0 };
    mdxModel_t model = { .emitters = &emitter };
    size_t const size = sizeof(model.info.name);
    memset(model.info.name, 'x', size);
    strlcpy(model.info.animationFile, "Fountain.mdx", sizeof(model.info.animationFile));
    MDLX_PrepareInstancing(&model);
    T_ASSERT(!emitter.water);

    memcpy(model.info.name + size - 6, "GEYSER", 6);
    MDLX_PrepareInstancing(&model);
    T_ASSERT(emitter.water);
}
