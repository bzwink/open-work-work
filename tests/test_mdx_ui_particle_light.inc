/*
 * test_mdx_ui_particle_light.inc - which particles Enhanced lighting lights (included by test_mdx_ui.c, which owns the draw
 * capture). The rain of UI\\Glues\\MainMenu\\MainMenu3d is white, blended and marked Unshaded; it was lit and fell nearly black.
 */

/* Lit and unshaded particles never share a draw under Enhanced lighting; Classic lights neither and keeps one draw. */
TEST(mdx_ui, enhanced_lighting_leaves_unshaded_particles_alone) {
    FOR_LOOP(mode, 2) {
        test_particles_reset();
        tr.scene.mode = mode;
        FOR_LOOP(i, 4) {
            cparticle_t *p = R_SpawnParticle();
            T_ASSERT(!p->unshaded);
            *p = (cparticle_t){ .next = p->next, .texture = particle_textures, .lifespan = 1, .midtime = 128,
                .size = {1, 1, 1}, .blend_mode = BLEND_MODE_BLEND, .unshaded = i < 2 };
        }
        R_DrawParticles();
        T_EQ(pcap.draws, mode == LIGHTING_ENHANCED ? 2 : 1);
        T_ASSERT(!pcap.lits[0] || !pcap.lits[1]);
        if (mode == LIGHTING_ENHANCED) T_ASSERT(pcap.lits[0] != pcap.lits[1]);
        else T_ASSERT(!pcap.lits[0]);
    }
    tr.scene.mode = LIGHTING_CLASSIC;
    test_particles_reset();
}
