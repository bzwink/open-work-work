/* A step in a flat floor casts contact shade only in explored terrain. The depth stays identical between draws. */
static cstring_t scene_pixels_cvar(cstring_t name, cstring_t fallback) {
    if (!strcmp(name, "r_contact_shading")) return "1";
    if (!strcmp(name, "r_bloom")) return "100";
    return fallback;
}

TEST(renderer_shadow_pixels, contact_shading_respects_hidden_ground_and_bloom_spreads) {
    enum { SIDE = 64 };
    SDL_Window *window = pixels_window();
    if (!window) return;
    viewDef_t const saved = tr.viewDef;
    texture_t *old_white = (texture_t *)tr.texture[TEX_WHITE];
    postSceneView_t view = { .size = { SIDE, SIDE } };
    tr.viewDef = (viewDef_t){ .rdflags = RDF_NOFOG | RDF_NOFOGMASK };
    Matrix4_identity(&tr.viewDef.viewProjectionMatrix);
    Matrix4_identity(&tr.viewDef.textureMatrix);
    FOR_LOOP(i, 3) tr.viewDef.viewProjectionMatrix.v[i * 5] = 0.02f;
    tr.buffer[RBUF_TEMP1] = R_MakeVertexArrayObject(NULL, 0);
    R_InitTextureFormats();
    R_InvalidateTextureBindingCache();
    texture_t *fog = R_AllocateTexture(1, 1);
    tr.texture[TEX_WHITE] = fog;
    view.color = pixels_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIDE, SIDE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    view.depth = pixels_texture();
    /* Supply the shader's depth samples directly. The Metal backend clears depth only to 1. */
    color32_t depth[SIDE][SIDE];
    FOR_LOOP(y, SIDE) FOR_LOOP(x, SIDE) depth[y][x] = (color32_t){ x < SIDE / 2 ? 128 : 153, 0, 0, 255 };
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIDE, SIDE, 0, GL_RGBA, GL_UNSIGNED_BYTE, depth);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    R_InvalidateTextureBindingCache(); /* pixels_texture binds directly */
    glGenFramebuffers(1, &view.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, view.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, view.color, 0);
    T_EQ(glCheckFramebufferStatus(GL_FRAMEBUFFER), GL_FRAMEBUFFER_COMPLETE);
    T_ASSERT(!R_PostWanted());
    ri.CvarString = scene_pixels_cvar;
    T_ASSERT(R_PostWanted());
    FOR_LOOP(visible, 2) {
        uint8_t const v = visible ? 255 : 0;
        color32_t row[SIDE];
        R_LoadTextureMipLevel(fog, &(texMip_t){ &(color32_t){ v, v, v, 255 }, 1, 1, 0, PIXEL_RGBA });
        glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        R_PostContact(&view, &tr.viewDef);
        glReadPixels(0, SIDE / 2, SIDE, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
        T_EQ(glGetError(), GL_NO_ERROR);
        int darkest = 255;
        FOR_LOOP(i, SIDE / 2) darkest = MIN(darkest, row[i].r);
        if (visible) T_ASSERT(darkest < 245);
        else T_EQ(darkest, 255);
        T_EQ(row[SIDE - 4].r, 255);
    }

    /* A red patch lights the black pixel just outside it only while bloom is on. */
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, SIDE / 2, SIDE);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    FOR_LOOP(enabled, 2) {
        color32_t pixel;
        ri.CvarString = enabled ? scene_pixels_cvar : pixels_cvar;
        R_PostBloom(&view);
        glReadPixels(SIDE / 2 + 1, SIDE / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &pixel);
        T_EQ(glGetError(), GL_NO_ERROR);
        T_EQ(pixel.r > 0, enabled);
        T_EQ(pixel.b, 0);
    }
    R_ShutdownPost();
    R_ReleaseVertexArrayObject(tr.buffer[RBUF_TEMP1]);
    tr.buffer[RBUF_TEMP1] = NULL;
    R_ReleaseTexture(fog);
    tr.texture[TEX_WHITE] = old_white;
    tr.viewDef = saved;
    glDeleteFramebuffers(1, &view.fbo);
    glDeleteTextures(1, &view.color);
    glDeleteTextures(1, &view.depth);
    pixels_close(window);
}
