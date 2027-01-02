/* Meshes of a Reforged model (MDX 1800): a vertex has its own four bones, and a mesh comes once per level of detail.
 * Included by test_renderer_model.c. The layers are in test_mdx_texture.c, the maps' pictures in test_blp_upload.inc. */

/* One triangle whose three vertices hang on `skin`, of detail level `lod`. */
static void mdx_put_reforged_geoset(uint8_t **p, mdxBoneSkin_t const *skin, uint32_t lod) {
    uint8_t *size = *p;
    *p += 4;
    mdx_put_fourcc(p, MAKEFOURCC('V','R','T','X')); mdx_put_u32(p, 3);
    FOR_LOOP(i, 9) mdx_put_f32(p, (float)(lod * 100 + i));
    mdx_put_fourcc(p, MAKEFOURCC('N','R','M','S')); mdx_put_u32(p, 3);
    FOR_LOOP(i, 9) mdx_put_f32(p, i % 3 == 2 ? 1 : 0);
    mdx_put_fourcc(p, MAKEFOURCC('P','V','T','X')); mdx_put_u32(p, 3);
    FOR_LOOP(i, 3) { uint16_t const at = (uint16_t)i; memcpy(*p, &at, 2); *p += 2; }
    mdx_put_fourcc(p, TEST_MDX_ID_MATS); mdx_put_u32(p, 0);
    FOR_LOOP(i, 3) mdx_put_u32(p, 0); /* material, group, selectable */
    mdx_put_u32(p, lod);
    memset(*p, 'n', 80); *p += 80; /* the mesh's name */
    FOR_LOOP(i, 7) mdx_put_f32(p, 0);
    mdx_put_u32(p, 0);
    mdx_put_fourcc(p, MAKEFOURCC('T','A','N','G')); mdx_put_u32(p, 3);
    FOR_LOOP(i, 12) mdx_put_f32(p, 1);
    mdx_put_fourcc(p, MAKEFOURCC('S','K','I','N')); mdx_put_u32(p, 3 * 2 * MAX_SKIN_BONES);
    memcpy(*p, skin, 3 * sizeof(*skin)); *p += 3 * sizeof(*skin);
    mdx_put_fourcc(p, MAKEFOURCC('U','V','A','S')); mdx_put_u32(p, 1);
    mdx_put_fourcc(p, MAKEFOURCC('U','V','B','S')); mdx_put_u32(p, 3);
    FOR_LOOP(i, 6) mdx_put_f32(p, 0.5f);
    uint32_t const bytes = (uint32_t)(*p - size);
    memcpy(size, &bytes, sizeof(bytes));
}

static mdxBoneSkin_t const test_reforged_skin[3] = {
    { { 5, 6, 7, 0 }, { 10, 200, 45, 0 } },
    { { 300, 0, 0, 0 }, { 255, 0, 0, 0 } },
    { { 7, 300, 0, 0 }, { 128, 127, 0, 0 } },
};

TEST(renderer_model, mdx_reforged_vertex_keeps_its_own_bones_and_the_finest_detail_is_drawn) {
    uint8_t blob[2048] = {0}, *p = blob;
    mdx_put_fourcc(&p, TEST_MDX_ID_MDLX);
    mdx_put_fourcc(&p, TEST_MDX_ID_VERS); mdx_put_u32(&p, 4); mdx_put_u32(&p, MDX_VERSION_REFORGED);
    mdx_put_fourcc(&p, TEST_MDX_ID_GEOS);
    uint8_t *block = p;
    p += 4;
    mdx_put_reforged_geoset(&p, test_reforged_skin, 1);
    mdx_put_reforged_geoset(&p, test_reforged_skin, 0);
    uint32_t const bytes = (uint32_t)(p - block - 4);
    memcpy(block, &bytes, sizeof(bytes));
    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.error = test_error;
    mdxModel_t *model = R_ParseModelMDLX_CPU(blob, (uint32_t)(p - blob));
    T_NOT_NULL(model);
    mdxGeoset_t *geo = model->geosets;
    T_NOT_NULL(geo); T_NULL(geo->next);
    T_EQ(geo->lod, 0); T_FEQ(geo->vertices[0].x, 0, 0.001f);
    T_EQ(geo->num_matrices, 3); /* ray picking: each vertex in the group of its heaviest bone */
    T_EQ(geo->matrices[(uint8_t)geo->vertexGroups[0]], 6);
    T_EQ(geo->matrices[(uint8_t)geo->vertexGroups[1]], 300);
    T_EQ(geo->matrices[(uint8_t)geo->vertexGroups[2]], 7);
    vertex_t vertices[3];
    uint16_t indices[3];
    MDX_PackModelGeometry(model, vertices, indices);
    T_EQ(geo->num_matrixPalette, 4); /* 5, 6, 7 and 300; a bone of no weight takes no place */
    FOR_LOOP(v, 3) {
        uint32_t sum = 0;
        FOR_LOOP(i, MAX_SKIN_BONES) {
            uint8_t const weight = vertices[v].boneWeight[i];
            if (!weight) continue;
            sum += weight;
            uint32_t from = 0;
            while (from < MAX_SKIN_BONES && test_reforged_skin[v].weight[from] != weight) from++;
            T_ASSERT(from < MAX_SKIN_BONES);
            T_EQ(geo->matrixPalette[vertices[v].skin[i]].first, test_reforged_skin[v].bone[from]);
            T_ASSERT(weight <= vertices[v].boneWeight[0]); /* the shader takes a full first weight as the only one */
        }
        T_EQ(sum, 255);
    }
    MDLX_Release(model);
}

/* 213 triangles, each on its own bone: more than a draw's palette holds. */
TEST(renderer_model, mdx_reforged_mesh_of_more_bones_than_a_draw_holds_becomes_several) {
    enum { BONES = 213, VERTS = BONES * 3 };
    static vertex_t vertices[VERTS * 2];
    static uint16_t indices[VERTS];
    mdxModel_t model = {0};
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    mdxGeoset_t *geo = test_alloc(sizeof(*geo));
    *geo = (mdxGeoset_t){ .vertices = test_alloc(VERTS * sizeof(vec3_t)), .normals = test_alloc(VERTS * sizeof(vec3_t)),
        .texcoord = test_alloc(VERTS * sizeof(vec2_t)), .triangles = test_alloc(VERTS * sizeof(short)),
        .skin = test_alloc(VERTS * sizeof(mdxBoneSkin_t)), .num_vertices = VERTS, .num_normals = VERTS,
        .num_texcoord = VERTS, .num_texcoordChannels = 1, .num_triangles = VERTS };
    FOR_LOOP(i, VERTS) {
        geo->triangles[i] = (short)i;
        geo->skin[i] = (mdxBoneSkin_t){ .bone = { (uint16_t)(300 + i / 3) }, .weight = { 255 } };
    }
    model.geosets = geo;
    MDX_SplitGeosets(&model);
    T_NOT_NULL(geo->next); T_NULL(geo->next->next);
    T_EQ(geo->num_triangles, 128 * 3); T_EQ(geo->next->num_triangles, 85 * 3);
    MDX_PackModelGeometry(&model, vertices, indices);
    uint32_t base = 0, elem = 0;
    FOR_EACH_LIST(mdxGeoset_t, part, model.geosets) {
        FOR_LOOP(i, part->num_triangles) {
            vertex_t const *vertex = vertices + base + indices[elem + i];
            T_EQ(part->matrixPalette[vertex->skin[0]].first, 300 + (int)(elem + i) / 3);
        }
        base += part->num_vertices, elem += part->num_triangles;
    }
    MDLX_ReleaseModelGeoset(model.geosets); /* and the one after it */
}

/* A custom map can bring any file: skin values for 3 vertices must not be read for the 6 of a second vertex block. */
TEST(renderer_model, mdx_reforged_skin_of_another_vertex_count_is_dropped) {
    uint8_t data[1024] = {0}, *p = data;
    mdx_put_reforged_geoset(&p, test_reforged_skin, 0);
    mdx_put_fourcc(&p, MAKEFOURCC('V','R','T','X')); mdx_put_u32(&p, 6);
    FOR_LOOP(i, 18) mdx_put_f32(&p, 0);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    mdxGeoset_t *geo = test_alloc(sizeof(*geo));
    sizeBuf_t block = { .data = data + 4, .cursize = (uint32_t)(p - data) - 4 };
    ReadReforgedGeoset(&block, geo);
    T_EQ(geo->num_vertices, 6);
    T_NULL(geo->skin);
    MDLX_ReleaseModelGeoset(geo);
}

/* The file's field holds more than a path of ours: a long name got its end cut off, and Linux refused to compile it. */
TEST(renderer_model, mdx_reforged_texture_name_takes_the_prefix_only_where_it_fits) {
    enum { PREFIX = sizeof(BZ_REFORGED_PREFIX) - 1 };
    mdxTexture_t texture = { .path = "Units\\Hero_Diffuse.tif" };
    MDLX_NameReforgedTexture(&texture);
    T_STREQ(texture.path, BZ_REFORGED_PREFIX "Units\\Hero_Diffuse.tif");
    memset(texture.path, 'a', sizeof(texture.path));
    MDLX_NameReforgedTexture(&texture);
    FOR_LOOP(i, sizeof(texture.path)) T_EQ(texture.path[i], 'a');
    texture.path[sizeof(texture.path) - 1 - PREFIX] = '\0';
    MDLX_NameReforgedTexture(&texture);
    T_EQ(strlen(texture.path), sizeof(texture.path) - 1);
    T_EQ(memcmp(texture.path, BZ_REFORGED_PREFIX "aaa", PREFIX + 3), 0);
}
