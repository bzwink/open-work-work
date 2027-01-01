/* test_mdx_ui_glow_lights.inc - the lights Enhanced lighting makes of glowing particles (included by test_mdx_ui.c). */

TEST(mdx_ui, a_recycled_particle_forgets_both_lighting_flags) {
    test_particles_reset();
    cparticle_t *p = R_SpawnParticle();
    p->glow = p->unshaded = true;
    R_DiscardParticle(p);
    cparticle_t *next = R_SpawnParticle();
    T_EQ(next, p);
    T_ASSERT(!next->glow);
    T_ASSERT(!next->unshaded);
    test_particles_reset();
}

/* One glowing particle of an emitter that stands at `pivot`, thrown `out` units along x. */
static void test_glow_particle(uint32_t emitter_id, float pivot, float out) {
    cparticle_t *p = R_SpawnParticle();
    *p = (cparticle_t){ .next = p->next, .texture = particle_textures, .lifespan = 1, .midtime = 128, .size = {255, 255, 255},
        .size_value_scale = 1, .size_time_scale = 1, .color = {{255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}},
        .org = {pivot + out, 0, 0}, .pivot = {pivot, 0, 0}, .emitter_id = emitter_id, .placed = true, .glow = true };
}

/* Fires in a row share lights by where they stand. By where their sparks were, in the order of the particle list, which
 * changes each frame, other fires joined every frame and the light around them flashed. */
TEST(mdx_ui, the_same_fires_share_a_light_in_every_frame) {
    particleGlow_t glows[8];
    color32_t const glow = particle_textures[0].glow;
    particle_textures[0].glow = (color32_t){255, 128, 64, 255};
    FOR_LOOP(frame, 8) {
        test_particles_reset();
        FOR_LOOP(i, 4) {
            uint32_t const fire = (i * 3 + frame) & 3; /* another one spawned last each frame */
            test_glow_particle(fire + 1, 100.0f * (float)fire, (frame + fire) & 1 ? 40.0f : -40.0f);
        }
        uint32_t const count = R_ParticleGlows(glows, 8);
        T_EQ(count, 4u);
        T_EQ(R_MergeGlows(glows, count, 128.0f), 2u); /* the fires at 0 and 100, and those at 200 and 300 */
        T_FEQ(glows[0].pos.x, 50.0f, 0.01f);
        T_FEQ(glows[1].pos.x, 250.0f, 0.01f);
        T_FEQ(glows[0].flux, glows[1].flux, 0.01f * glows[0].flux);
    }
    particle_textures[0].glow = glow;
    test_particles_reset();
}
