/* A model 64 or more outside the playable area draws black where visible (#1766). The weight is one per model
 * (R_W3BoundaryObject, tested in test-renderer-fow); an instanced unit carries it in its draw record's second texel,
 * z, which the model program hands to its object fog with the fog coordinate (v_texcoord2.z). */
TEST(mdx_instance, a_boundary_models_draw_record_carries_its_weight) {
    static testCrowdModel_t t;
    static renderEntity_t entities[2];
    ri.MemAlloc = test_mem_alloc; ri.MemFree = test_mem_free;
    test_crowd_model(&t);
    entities[0] = (renderEntity_t){ .model = &t.handle, .origin = { 0, 0, 0 }, .frame = 500, .oldframe = 500 };
    entities[1] = (renderEntity_t){ .model = &t.handle, .origin = { MDX_TEST_BOUNDARY_X, 0, 0 }, .frame = 500,
                                    .oldframe = 500 };
    tr.viewDef = (viewDef_t){ .entities = entities, .num_entities = 2, .time = 1000 };
    MDLX_InstanceBegin();
    inst.max_rows = 4; /* GL is mocked: no GL_MAX_TEXTURE_SIZE */
    MDLX_InstanceBegin();
    tr.render_phase = RENDER_PHASE_SOLID;
    FOR_LOOP(i, 2) T_ASSERT(test_crowd_submit(&entities[i], &t.model));
    uint32_t const records = MDLX_InstanceStats().records;
    MDLX_InstanceFlush();
    vec4_t const *record = inst.texels + inst.count - records * MDX_INSTANCE_RECORD_TEXELS;
    uint32_t outside = 0;
    FOR_LOOP(i, records) {
        float const weight = record[i * MDX_INSTANCE_RECORD_TEXELS + 1].z;
        T_ASSERT(weight == 0.0f || weight == 1.0f);
        outside += weight == 1.0f;
    }
    T_EQ(outside, records / 2); /* the one outside, in each of its layers' batches */
    MDLX_InstanceEnd();
    MDLX_InstanceShutdown();
}

/* Particles leave by the nodes of the pose bound last. With real-time shadows an instance's pose is bound in the shadow
 * pass, and the solid pass reused only its texels: a fire's flames then flew along the nodes of whichever model had
 * been posed last. Its own pose is bound again there, and only for a model with emitters. */
TEST(mdx_instance, the_solid_pass_binds_the_pose_its_particles_read) {
    static testCrowdModel_t t;
    static renderEntity_t entities[2];
    static mdxParticleEmitter_t emitter;
    ri.MemAlloc = test_mem_alloc; ri.MemFree = test_mem_free;
    FOR_LOOP(burning, 2) {
        test_crowd_model(&t);
        t.model.emitters = burning ? &emitter : NULL;
        FOR_LOOP(i, 2)
            entities[i] = (renderEntity_t){ .model = &t.handle, .frame = 500 + i, .oldframe = 500 + i };
        tr.viewDef = (viewDef_t){ .entities = entities, .num_entities = 2, .time = 1000 };
        MDLX_InstanceBegin();
        inst.max_rows = 4; /* GL is mocked: no GL_MAX_TEXTURE_SIZE */
        MDLX_InstanceBegin();
        tr.render_phase = RENDER_PHASE_LIGHTS;
        FOR_LOOP(i, 2) T_ASSERT(test_crowd_submit(&entities[i], &t.model));
        uint32_t const binds = test_sample_binds;
        tr.render_phase = RENDER_PHASE_SOLID;
        T_ASSERT(test_crowd_submit(&entities[0], &t.model));
        T_EQ(test_sample_binds - binds, burning);
        if (burning) T_EQ(test_sample_bound, 500);
        MDLX_InstanceFlush();
        MDLX_InstanceEnd();
        MDLX_InstanceShutdown();
    }
}
