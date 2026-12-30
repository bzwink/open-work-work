/* A fire 90 over level ground and a caster 60 over it, 45 to 90 to its right: the shadow falls 135 to 270 out.
 * Each pixel is a ground point, 540 to each side of the fire. */
#define SHADER_TYPE edgeState_t
static shader_desc_t const sd_local_shadow = {
    .Name = "local_shadow",
    .Uniforms = {
        UNIFORM(lightMode, UT_INT, PRECISION_LOW),
        UNIFORM(depth, UT_SAMPLER_2D, PRECISION_HIGH),
        UNIFORM(localShadows, UT_SAMPLER_2D, PRECISION_HIGH),
    },
    .Attributes = { ATTRIB(position, attrib_position, UT_FLOAT_VEC3) },
    .VertexBody = "vec4 vert() { return vec4(a_position, 1.0); }\n",
    .FragmentBody =
        BZ_ENHANCED_FOG_GLSL
        BZ_SHADOW_GLSL
        "mat4 u_lights[8];\n"
        "const int u_lightCount = 1;\n"
        "const int u_hdrScene = 0;\n"
        BZ_ENHANCED_LIGHT_GLSL
        "vec4 frag() {\n"
        "  vec3 d = vec3(-(gl_FragCoord.x - 32.0) / 32.0 * 540.0, 0.0, 90.0);\n"
        "  return vec4(enh_local_shadow(d, 0.0), enh_local_shadow(d, 1.0), enh_local_shadow(vec3(d.xy, 0.0), 0.0), 1.0);\n"
        "}\n",
};
static shader_desc_t const sd_local_caster = {
    .Name = "local_caster",
    .Uniforms = { UNIFORM(lightMode, UT_INT, PRECISION_LOW) },
    .Attributes = { ATTRIB(position, attrib_position, UT_FLOAT_VEC3) },
    .VertexBody = "vec4 vert() { return vec4(a_position, 1.0); }\n",
    .FragmentBody = "vec4 frag() { return vec4(1.0); }\n",
};
#undef SHADER_TYPE

TEST(renderer_shadow_pixels, a_fire_casts_the_shadow_of_what_stands_beside_it) {
    SDL_Window *window = pixels_window();
    if (!window) return;
    struct { shaderProg_t prog; edgeState_t state; } caster = {0}, ground = {0};
    int const size = BZ_LOCAL_SHADOW_SIZE * 2;
    vec3_t const fire = {0, 0, 90};
    mat4_t const view = R_LocalShadowMatrix(&fire);
    vertex_t quad[6] = {0};
    color32_t row[64];
    GLuint fbo, depth;
    GLenum const none = GL_NONE;
    R_AddQuad(quad, &(rect_t){45, -45, 45, 90}, &(rect_t){0,0,1,1}, COLOR32_WHITE, 0);
    FOR_LOOP(i, 6) {
        vec3_t at = quad[i].position;
        at.z = 60;
        quad[i].position = Matrix4_multiply_vector3(&view, &at);
    }
    buffer_t *casting = R_MakeVertexArrayObject(quad, 6), *all = pixels_quad();
    depth = pixels_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
    glDrawBuffers(1, &none); glReadBuffer(GL_NONE);
    T_EQ(glCheckFramebufferStatus(GL_FRAMEBUFFER), GL_FRAMEBUFFER_COMPLETE);
    glDisable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glDepthFunc(GL_LEQUAL);
    glClear(GL_DEPTH_BUFFER_BIT);
    glViewport(0, 0, BZ_LOCAL_SHADOW_SIZE, BZ_LOCAL_SHADOW_SIZE);
    R_LoadShader(&sd_local_caster, NULL, &caster);
    R_ApplyShader(&caster);
    R_DrawBuffer(casting, 6);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, 64, 1);
    R_LoadShader(&sd_local_shadow, "#define BZ_LOCAL_SHADOWS 1\n", &ground);
    ground.state.localShadows = BZ_LOCAL_SHADOW_UNIT;
    R_ActiveTexture(GL_TEXTURE0 + BZ_LOCAL_SHADOW_UNIT);
    R_BindGLTexture(GL_TEXTURE_2D, depth);
    R_ApplyShader(&ground);
    R_DrawBuffer(all, 6);
    glReadPixels(0, 0, 64, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
    T_EQ(glGetError(), GL_NO_ERROR);
    T_EQ(row[44].r, 0); /* in the caster's shadow */
    T_EQ(row[36].r, 255); T_EQ(row[52].r, 255); T_EQ(row[20].r, 255); /* before it, past it, across the fire */
    T_EQ(row[44].g, 255); /* another light's tile */
    T_EQ(row[44].b, 255); /* a point level with the fire */
    R_ActiveTexture(GL_TEXTURE0);
    R_DeleteShader(&caster.prog); R_DeleteShader(&ground.prog);
    R_ReleaseVertexArrayObject(casting); R_ReleaseVertexArrayObject(all);
    glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &depth);
    pixels_close(window);
}

/* A torch does not shadow its own light. Outside that pass every entity draws. */
TEST(renderer_shadow_pixels, a_fire_is_left_out_of_its_own_shadows) {
    renderEntity_t torch = { .origin = {100, 0, 0}, .radius = 20, .scale = 1 }, unit = { .origin = {300, 0, 0}, .radius = 20, .scale = 1 };
    tr.local_caster = (vec3_t){110, 0, 90};
    tr.local_casting = true;
    T_ASSERT(R_LocalShadowSource(&torch));
    T_ASSERT(!R_LocalShadowSource(&unit));
    tr.local_casting = false;
    T_ASSERT(!R_LocalShadowSource(&torch));
}
