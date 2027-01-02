/*
 * r_mdx_reforged.inc - the parts of a Reforged model (MDX 1800) that differ from a classic one (MDX 800); part of
 * r_mdx_load.c. Documented in docs/games/warcraft-3/reforged-models.md.
 *
 * A layer names one texture per slot in place of one in all, a vertex has its own four bones and weights in place of a
 * matrix group, and a mesh comes once per level of detail.
 */
#define MDX_REFORGED_GEOSET_NAME 80 // bytes of a geoset's name, which nothing here uses
#define MDX_REFORGED_LIGHT_EXTRA 4 // bytes between a light's type and its attenuation, 0 in every stock model
#define MDX_REFORGED_CAMERA_SIZE 0xffffffu // the size's bits in a camera's first word; a version is in the top byte

static void MDLX_SkipBytes(sizeBuf_t *buffer, uint64_t bytes) {
    buffer->readcount = (uint32_t)MIN((uint64_t)buffer->readcount + bytes, (uint64_t)buffer->cursize);
}

/* Ray picking poses whole matrix groups (r_mdx_trace.c), so every vertex gets the group of its heaviest bone. */
static void MDLX_GroupByHeaviestBone(mdxGeoset_t *geoset) {
    uint32_t const verts = (uint32_t)geoset->num_vertices;
    short group_of[MDX_MAX_NODES];
    memset(group_of, 0xff, sizeof(group_of));
    SAFE_DELETE(geoset->vertexGroups, ri.MemFree);
    geoset->vertexGroups = ri.MemAlloc(verts);
    SAFE_DELETE(geoset->matrices, ri.MemFree);
    SAFE_DELETE(geoset->matrixGroupSizes, ri.MemFree);
    geoset->matrices = ri.MemAlloc(256 * sizeof(int));
    geoset->matrixGroupSizes = ri.MemAlloc(256 * sizeof(int));
    geoset->num_matrices = 0;
    FOR_LOOP(v, verts) {
        mdxBoneSkin_t const *skin = &geoset->skin[v];
        uint32_t best = 0;
        for (uint32_t i = 1; i < MAX_SKIN_BONES; i++) if (skin->weight[i] > skin->weight[best]) best = i;
        uint32_t const bone = MIN(skin->bone[best], MDX_MAX_NODES - 1);
        if (group_of[bone] < 0 && geoset->num_matrices < 256) {
            geoset->matrixGroupSizes[geoset->num_matrices] = 1;
            geoset->matrices[geoset->num_matrices] = (int)bone;
            group_of[bone] = (short)geoset->num_matrices++;
        }
        geoset->vertexGroups[v] = (char)MAX(0, group_of[bone]);
    }
    geoset->num_matrixGroupSizes = geoset->num_matrices;
    geoset->num_vertexGroups = (int)verts;
}

static void ReadReforgedGeoset(sizeBuf_t *buffer, mdxGeoset_t *geoset) {
    uint32_t header, uvset = 0;
    int skinned = 0;
    while (MSG_Read(buffer, &header, 4)) {
        switch (header) {
            case ID_VRTX: SFileReadArray2(buffer, geoset, vertices, sizeof(vec3_t)); break;
            case ID_NRMS: SFileReadArray2(buffer, geoset, normals, sizeof(vec3_t)); break;
            case ID_PTYP: SFileReadArray2(buffer, geoset, primitiveTypes, sizeof(int)); break;
            case ID_PCNT: SFileReadArray2(buffer, geoset, primitiveCounts, sizeof(int)); break;
            case ID_PVTX: SFileReadArray2(buffer, geoset, triangles, sizeof(short)); break;
            case ID_GNDX: SFileReadArray2(buffer, geoset, vertexGroups, sizeof(char)); break;
            case ID_MTGC: SFileReadArray2(buffer, geoset, matrixGroupSizes, sizeof(int)); break;
            case ID_UVAS: MSG_Read(buffer, &geoset->num_texcoordChannels, sizeof(int)); break;
            case ID_UVBS: if (!ReadGeosetUVs(buffer, geoset, uvset++)) return; break;
            case ID_TANG: MDLX_SkipBytes(buffer, (uint64_t)(uint32_t)MSG_ReadLong(buffer) * sizeof(vec4_t)); break;
            case ID_MATS:
                SFileReadArray2(buffer, geoset, matrices, sizeof(int));
                MSG_Read(buffer, &geoset->materialID, sizeof(int));
                MSG_Read(buffer, &geoset->group, sizeof(int));
                MSG_Read(buffer, &geoset->selectable, sizeof(int));
                geoset->lod = MSG_ReadLong(buffer);
                MDLX_SkipBytes(buffer, MDX_REFORGED_GEOSET_NAME);
                MSG_Read(buffer, &geoset->default_bounds, sizeof(mdxBounds_t));
                SFileReadArray2(buffer, geoset, bounds, sizeof(mdxBounds_t));
                break;
            case ID_SKIN: {
                uint32_t const count = MSG_ReadLong(buffer), bytes = (uint32_t)geoset->num_vertices * sizeof(mdxBoneSkin_t);
                if (bytes && count == bytes / sizeof(uint16_t) && bytes <= buffer->cursize - buffer->readcount) {
                    SAFE_DELETE(geoset->skin, ri.MemFree);
                    geoset->skin = ri.MemAlloc(bytes);
                    MSG_Read(buffer, geoset->skin, bytes);
                    skinned = geoset->num_vertices;
                } else {
                    if (count) fprintf(stderr, "MDX: geoset has %u skin values for %d vertices\n", count, geoset->num_vertices);
                    MDLX_SkipBytes(buffer, (uint64_t)count * sizeof(uint16_t));
                }
                break;
            }
            default: PrintTag(header); break;
        }
    }
    if (geoset->num_vertices && uvset != MAX(1, geoset->num_texcoordChannels)) geoset->num_texcoordChannels = -1;
    if (geoset->skin && skinned != geoset->num_vertices) SAFE_DELETE(geoset->skin, ri.MemFree); /* a second VRTX */
    if (geoset->skin) MDLX_GroupByHeaviestBone(geoset);
}

static void ReadReforgedLayer(sizeBuf_t *buffer, mdxMaterialLayer_t *layer) {
    enum { SLOT_COLOR, SLOT_NORMAL, SLOT_ORM, SLOT_EMISSIVE, SLOT_TEAM };
    static int8_t const map_of[] = { [SLOT_NORMAL] = MDX_MAP_NORMAL, [SLOT_ORM] = MDX_MAP_ORM,
                                     [SLOT_EMISSIVE] = MDX_MAP_EMISSIVE, [SLOT_TEAM] = MDX_MAP_TEAM };
    struct { uint32_t blend, flags, texture, transform, coord; float alpha, emissive, fresnel[5]; uint32_t hd, count; } head;
    uint32_t slot = SLOT_COLOR, texture = 0, header;
    if (!MSG_Read(buffer, &head, sizeof(head))) return;
    layer->blendMode = head.blend;
    memcpy(&layer->flags, &head.flags, sizeof(layer->flags));
    layer->transformId = head.transform;
    layer->coordId = (int)head.coord;
    layer->staticAlpha = head.alpha;
    layer->emissive = head.emissive;
    layer->hd = head.hd != 0;
    FOR_LOOP(i, MDX_MAP_COUNT) layer->maps[i] = UINT32_MAX;
    FOR_LOOP(i, head.count) {
        uint32_t const start = buffer->readcount;
        MSG_Read(buffer, &texture, sizeof(texture));
        MSG_Read(buffer, &slot, sizeof(slot));
        if (buffer->readcount == start) return;
        bool const played = buffer->readcount + 4 <= buffer->cursize &&
            !memcmp(buffer->data + buffer->readcount, "KMTF", 4);
        /* Fix: a slot that is a flipbook has neither its number nor a texture, both are 0, so it is known by its place:
         * every stock layer lists its slots in order. The ripples of 89 waters were read as a second colour and dropped,
         * and a fountain's pool was lit by the placeholder's squares. */
        if (played) slot = i;
        if (slot == SLOT_COLOR) layer->textureId = texture;
        else if (slot <= SLOT_TEAM) layer->maps[map_of[slot]] = texture;
        if (played) {
            mdxKeyTrack_t *unused = NULL;
            mdxKeyTrack_t **track = slot == SLOT_COLOR ? &layer->flipbook :
                slot <= SLOT_TEAM ? &layer->frames[map_of[slot]] : &unused;
            SAFE_DELETE(*track, ri.MemFree);
            MSG_Read(buffer, &header, 4);
            ReadKeyTrack(buffer, TDATA_INT1, track);
            SAFE_DELETE(unused, ri.MemFree);
        }
    }
    while (MSG_Read(buffer, &header, 4)) {
        mdxKeyTrack_t *unused = NULL;
        switch (header) {
            case ID_KMTA: ReadKeyTrack(buffer, TDATA_FLOAT1, &layer->alpha); break;
            case ID_KMTE: ReadKeyTrack(buffer, TDATA_FLOAT1, &layer->glow); break;
            case ID_KFC3: ReadKeyTrack(buffer, TDATA_FLOAT3, &unused); break; /* the rim light's, which is not drawn */
            case ID_KFCA:
            case ID_KFTC: ReadKeyTrack(buffer, TDATA_FLOAT1, &unused); break;
            default: PrintTag(header); return;
        }
        SAFE_DELETE(unused, ri.MemFree);
    }
}

typedef mdxLight_t mdxReforgedLight_t;
typedef mdxGeoset_t mdxReforgedGeoset_t;
typedef mdxMaterial_t mdxReforgedMaterial_t;

static void ReadReforgedLight(sizeBuf_t *buffer, mdxLight_t *light) {
    ReadLightRecord(buffer, light, MDX_REFORGED_LIGHT_EXTRA);
}

/* Reforged's pictures are asked for by names of their own, so none of them lands on a classic model (reforged_files.h). */
static void MDLX_NameReforgedTexture(mdxTexture_t *texture) {
    size_t const prefix = sizeof(BZ_REFORGED_PREFIX) - 1, length = strnlen(texture->path, sizeof(texture->path));
    if (length + prefix >= sizeof(texture->path)) return; /* longer than the name of any file */
    memmove(texture->path + prefix, texture->path, length + 1);
    memcpy(texture->path, BZ_REFORGED_PREFIX, prefix);
}

static void ReadReforgedMaterial(sizeBuf_t *buffer, mdxMaterial_t *material) {
    uint32_t header;
    material->priority = MSG_ReadLong(buffer);
    material->flags = MSG_ReadLong(buffer);
    if (!MSG_Read(buffer, &header, 4) || header != ID_LAYS) return;
    if ((material->num_layers = MSG_ReadLong(buffer)) <= 0) return;
    material->layers = ri.MemAlloc(sizeof(mdxMaterialLayer_t) * material->num_layers);
    FOR_LOOP(i, material->num_layers) {
        sizeBuf_t layer = FileReadBlock(buffer);
        uint32_t const size = layer.cursize;
        ReadReforgedLayer(&layer, &material->layers[i]);
        MDLX_SkipBytes(buffer, size);
    }
}

/* The cameras' sizes have a version in the top byte, 3 in every stock model. */
static blockReadCode_t ReadReforgedCameras(sizeBuf_t *sb, mdxModel_t *model) {
    while (!FileIsAtEndOfBlock(sb)) {
        sizeBuf_t inner = FileReadBlock(sb);
        mdxCamera_t *camera = ri.MemAlloc(sizeof(*camera));
        inner.cursize &= MDX_REFORGED_CAMERA_SIZE;
        ReadCamera(&inner, camera);
        PUSH_BACK(mdxCamera_t, camera, model->cameras);
        if (!inner.cursize) return BLOCKREAD_ERROR;
        sb->readcount += inner.cursize;
    }
    return BLOCKREAD_OK;
}

/* One level of detail is drawn, the finest: at this game's camera distance a Mac draws it for every unit. A geoset
 * animation counts the levels too, so this comes after the two are joined. */
static void MDLX_DropFarGeosets(mdxModel_t *model) {
    int finest = INT32_MAX;
    FOR_EACH_LIST(mdxGeoset_t, geo, model->geosets) finest = MIN(finest, geo->lod);
    for (mdxGeoset_t **link = &model->geosets; *link;) {
        mdxGeoset_t *geo = *link;
        if (geo->lod == finest) { link = &geo->next; continue; }
        *link = geo->next;
        geo->next = NULL;
        MDLX_ReleaseModelGeoset(geo);
    }
}
