/*
 * stacked_sound.c — stacked regional ambient loops and Weather.slk AmbientSound (#3460).
 *
 * Campaign rivers, lakes and shores register many regions onto one sound handle via RegisterStackedSound;
 * rain and snow weather effects name an AmbienceSounds.slk row in TerrainArt\Weather.slk's AmbientSound
 * column. Retail 1.29.2 measurements (tools/oww.py retail --audio):
 * - Overlapping regions of one sound stack into a single loop (no additive gain).
 * - A viewer within DistanceCutoff of the nearest active rectangle's edge fades in over ~1.5 s; leaving
 *   cutoff or unregistering / disabling the effect fades out over ~1.0 s and stops.
 * - 3D stacked sounds (StreamLoop, LakeLoop, WavesLoop) pan toward the nearest region; 2D weather sounds
 *   (AmbientSoundRain, AmbientSoundTestWind) play centered with no distance attenuation.
 *
 * The doodads' loops (Doodads.slk soundLoop) go the same way when their row has NODUPLICATES and a DistanceCutoff, as
 * all of AmbienceSounds.slk's do: one loop per sound, at the nearest doodad. Each played by itself up to 3000 away, and
 * the ten waterfalls of NightElf06Interlude together drowned its voices. A building's construction loop
 * (BuildingSoundLabel) has the same flag and 2500, and is shared too, on the effects bus.
 *
 * Each distinct active sound index owns one model-less carrier edict. G_RunStackedAmbientSounds advances
 * every viewing machine's fade envelope once per server frame; G_CustomizeStackedAmbient reads that state
 * without mutating game state when building each machine's snapshot.
 */
#include "audio/stacked_sound.h"
#include "audio/script_playback.h"
#include "audio/sound_handle.h"
#include "common/stb_slk.h"
#include "core/machine.h"
#include "core/map_media.h"
#include "g_minimap_markers.h"
#include "g_unitrow.h"
#include "session/save_bytes.h"

enum {
    STACKED_MAX_MACHINES = 32,        // 32-bit G_ClientViewBit machine slots (MAX_PLAYERS + extra views)
    STACKED_MAX_CARRIERS = 64,        // distinct simultaneous stacked/weather loop sound indices
    STACKED_REGION_INIT_CAP = 32,     // initial heap capacity for registered stacked regions
    MAX_SAVE_STACKED_SOUNDS = 4096,   // corrupt-save guard; stock campaigns register ~110 regions
};

#define STACKED_FADE_IN_MS     1500.0f // ms; measured 1.29.2 fade-in on entering region/weather
#define STACKED_FADE_OUT_MS    1000.0f // ms; measured 1.29.2 fade-out on leaving cutoff or unregistering
#define STACKED_DEFAULT_CUTOFF 3000.0f // world units; fallback when neither label nor native sets cutoff
#define STACKED_WEATHER_CUTOFF 1000.0f // world units; fallback if a custom weather sound omits DistanceCutoff
#define STACKED_MATCH_EPS     1.0f    // world units; center/size tolerance for UnregisterStackedSound

typedef struct {
    PATHSTR file;
    PATHSTR label;
    box2_t bounds;
    float volume;
    float cutoff;
    uint8_t by_position;
    uint8_t positioned;
    uint8_t pad[2];
    int32_t sound_index;
} stackedRegion_t;

typedef struct {
    bool inuse;
    bool touched;
    int32_t sound_index;
    edict_t *ent;
    uint32_t ent_spawn_time;
    float fade[STACKED_MAX_MACHINES];
    float volume[STACKED_MAX_MACHINES];
    vec2_t origin[STACKED_MAX_MACHINES];
    uint8_t positioned[STACKED_MAX_MACHINES];
    bool effects[STACKED_MAX_MACHINES]; /* each viewer's nearest source determines the volume slider */
} stackedCarrier_t;

typedef struct {
    uint32_t id;
    cstring_t ambient_sound;
} weatherSoundRow_t;

typedef struct {
    bool in_range;
    float best_dist_sq;
    float volume;
    vec2_t origin;
    bool positioned;
    bool effects;
} viewerTarget_t;

static slkField_t const weather_sound_schema[] = {
    { "", offsetof(weatherSoundRow_t, id), STB_SLK_FOURCC },
    { "AmbientSound", offsetof(weatherSoundRow_t, ambient_sound), STB_SLK_STR },
    { NULL, 0, 0 },
};

static stackedRegion_t *regions;
static uint32_t region_count;
static uint32_t region_cap;
static stackedCarrier_t carriers[STACKED_MAX_CARRIERS];
static edict_t const *singles[MAX_GAME_ENTITIES]; /* this frame's doodads and buildings with a loop of that kind */
static uint32_t single_count;
static weatherSoundRow_t *weather_rows;
static uint32_t weather_row_count;
static bool weather_rows_loaded;

static bool G_SameCanonicalPath(cstring_t a, cstring_t b) {
    for (; *a && *b; a++, b++) {
        int const ca = *a == '/' ? '\\' : tolower((unsigned char)*a);
        int const cb = *b == '/' ? '\\' : tolower((unsigned char)*b);
        if (ca != cb) return false;
    }
    return *a == *b;
}

static bool G_SoundRowHasFlag(UnitAckSounds_t const *row, cstring_t flag_name) {
    char token[32];
    if (!row || !row->Flags) return false;
    for (unsigned i = 0; G_CsvToken(row->Flags, i, token, sizeof(token)); i++)
        if (!strcasecmp(token, flag_name)) return true;
    return false;
}

static void G_FreeWeatherSoundRows(void) {
    if (weather_rows) {
        FS_SLKFreeRows(weather_sound_schema, weather_rows, weather_row_count, sizeof(*weather_rows));
        weather_rows = NULL;
    }
    weather_row_count = 0;
    weather_rows_loaded = false;
}

static void G_EnsureWeatherSoundRows(void) {
    if (weather_rows_loaded) return;
    weather_rows_loaded = true;
    weather_row_count = Stb_SlkLoad("TerrainArt\\Weather.slk", weather_sound_schema,
                                    (void **)&weather_rows, sizeof(*weather_rows));
}

static cstring_t G_WeatherAmbientLabel(uint32_t effect_id) {
    G_EnsureWeatherSoundRows();
    FOR_LOOP(i, weather_row_count) {
        if (weather_rows[i].id != effect_id) continue;
        cstring_t const label = weather_rows[i].ambient_sound;
        return label && label[0] && strcmp(label, "-") && strcmp(label, "_") ? label : NULL;
    }
    return NULL;
}

#ifdef BZ_TESTS
void G_SetWeatherSoundSLK(cstring_t slk_text) {
    G_FreeWeatherSoundRows();
    if (!slk_text) return;
    weather_rows_loaded = true;
    weather_row_count = Stb_SlkLoadBuffer(slk_text, weather_sound_schema,
                                          (void **)&weather_rows, sizeof(*weather_rows));
}
#endif

static int G_ResolveRegionSoundIndex(cstring_t file, cstring_t label) {
    if (label && label[0]) {
        int const idx = G_ScenerySoundIndex(label);
        if (idx > 0 && idx < MAX_SOUNDS) return idx;
    }
    if (file && file[0]) {
        int const idx = GI_SoundIndex(&gi, file);
        if (idx > 0 && idx < MAX_SOUNDS) return idx;
    }
    return 0;
}

void G_ResetStackedAmbientSounds(void) {
    if (regions) {
        gi.MemFree(regions);
        regions = NULL;
    }
    region_count = 0;
    region_cap = 0;
    memset(carriers, 0, sizeof(carriers));
    G_FreeWeatherSoundRows();
}

/* A region repeats its sound, so a single 2D sound is no ambience. The campaigns register one, Furion's first line in
 * NightElf06Interlude, and it repeated under the others' lines. */
void G_RegisterStackedSound(gsound_t *sound, bool by_position, float width, float height) {
    if (!sound || (!sound->fileName[0] && !sound->creationLabel[0]) ||
        (!sound->looping && !sound->is3D)) return;
    if (!isfinite(width) || !isfinite(height)) return;
    int index = sound->soundIndex;
    if (index <= 0 || index >= MAX_SOUNDS) {
        float rate = 1.0f;
        index = G_ResolveScriptSoundSource(sound, &rate);
        sound->soundIndex = index;
    }
    if (index <= 0 || index >= MAX_SOUNDS) return;
    if (region_count == region_cap) {
        uint32_t const next = region_cap ? region_cap * 2 : STACKED_REGION_INIT_CAP;
        stackedRegion_t *grown = gi.MemAlloc(next * sizeof(*grown));
        if (!grown) {
            fprintf(stderr, "WC3 sound: out of memory registering stacked sound '%s'\n", sound->fileName);
            return;
        }
        if (regions) {
            memcpy(grown, regions, region_count * sizeof(*grown));
            gi.MemFree(regions);
        }
        regions = grown;
        region_cap = next;
    }
    float const hw = fabsf(width) * 0.5f, hh = fabsf(height) * 0.5f;
    float const cx = sound->position.x, cy = sound->position.y;
    stackedRegion_t *r = &regions[region_count++];
    memset(r, 0, sizeof(*r));
    strlcpy(r->file, sound->fileName, sizeof(r->file));
    strlcpy(r->label, sound->creationLabel, sizeof(r->label));
    r->bounds = (box2_t){ { cx - hw, cy - hh }, { cx + hw, cy + hh } };
    r->volume = MAX(0.0f, MIN(1.0f, sound->volume));
    r->cutoff = sound->distance_cutoff > 0.0f ? sound->distance_cutoff : STACKED_DEFAULT_CUTOFF;
    r->by_position = by_position ? 1 : 0;
    r->positioned = (by_position && sound->is3D) ? 1 : 0;
    r->sound_index = index;
}

void G_UnregisterStackedSound(gsound_t const *sound, bool by_position, float width, float height) {
    if (!sound || (!sound->fileName[0] && !sound->creationLabel[0])) return;
    float const hw = fabsf(width) * 0.5f, hh = fabsf(height) * 0.5f;
    float const cx = sound->position.x, cy = sound->position.y;
    FOR_LOOP(i, region_count) {
        stackedRegion_t const *r = &regions[i];
        bool const same_sound = (r->label[0] && sound->creationLabel[0] && !strcasecmp(r->label, sound->creationLabel)) ||
                                (r->file[0] && sound->fileName[0] && G_SameCanonicalPath(r->file, sound->fileName));
        if (!same_sound || (bool)r->by_position != by_position) continue;
        if (by_position) {
            float const rcx = (r->bounds.min.x + r->bounds.max.x) * 0.5f;
            float const rcy = (r->bounds.min.y + r->bounds.max.y) * 0.5f;
            float const rhw = (r->bounds.max.x - r->bounds.min.x) * 0.5f;
            float const rhh = (r->bounds.max.y - r->bounds.min.y) * 0.5f;
            if (fabsf(rcx - cx) > STACKED_MATCH_EPS || fabsf(rcy - cy) > STACKED_MATCH_EPS ||
                fabsf(rhw - hw) > STACKED_MATCH_EPS || fabsf(rhh - hh) > STACKED_MATCH_EPS)
                continue;
        }
        regions[i] = regions[--region_count];
        return;
    }
}

static bool G_CarrierEdictAlive(stackedCarrier_t const *c) {
    return c->ent && c->ent->inuse && c->ent->spawn_time == c->ent_spawn_time;
}

static stackedCarrier_t *G_FindOrCreateCarrier(int32_t sound_index) {
    static bool overflow_logged;
    stackedCarrier_t *free_slot = NULL;
    FOR_LOOP(i, STACKED_MAX_CARRIERS) {
        if (carriers[i].inuse && carriers[i].sound_index == sound_index) return &carriers[i];
        if (!carriers[i].inuse && !free_slot) free_slot = &carriers[i];
    }
    if (!free_slot) {
        if (!overflow_logged) {
            fprintf(stderr, "WC3 sound: more than %d distinct stacked ambient loops active\n", STACKED_MAX_CARRIERS);
            overflow_logged = true;
        }
        return NULL;
    }
    edict_t *ent = G_Spawn();
    if (!ent) return NULL;
    ent->s.flags |= EF_SOUND_AMBIENT;
    *free_slot = (stackedCarrier_t){
        .inuse = true,
        .sound_index = sound_index,
        .ent = ent,
        .ent_spawn_time = ent->spawn_time,
    };
    return free_slot;
}

static void G_ConsiderBox(viewerTarget_t *best, vec2_t cam, stackedRegion_t const *source, bool effects) {
    vec2_t nearest = cam;
    float dist_sq = 0.0f;
    if (source->by_position) {
        box2_t const *bounds = &source->bounds;
        nearest.x = MAX(bounds->min.x, MIN(cam.x, bounds->max.x));
        nearest.y = MAX(bounds->min.y, MIN(cam.y, bounds->max.y));
        float const dx = cam.x - nearest.x, dy = cam.y - nearest.y;
        dist_sq = dx * dx + dy * dy;
        if (dist_sq > source->cutoff * source->cutoff) return;
    }
    if (!best->in_range || dist_sq < best->best_dist_sq) {
        best->in_range = true;
        best->best_dist_sq = dist_sq;
        best->volume = source->volume;
        best->origin = nearest;
        best->positioned = source->positioned;
        best->effects = effects;
    }
}

/* A doodad or building whose loop the carrier of its sound plays. */
static bool G_IsSingleLoop(edict_t const *ent) {
    if (!ent->inuse || G_SoundIndexSingleCutoff(ent->s.sound) <= 0.0f) return false;
    if (ent->s.flags & EF_SOUND_AMBIENT) return ent->svflags & SVF_STATIC_SCENERY;
    return G_UnitIsStructure(ent);
}

static void G_EvaluateCarrierForMachine(stackedCarrier_t *c, uint32_t machine, uint32_t player, vec2_t cam) {
    viewerTarget_t best = { 0 };
    float const range = G_SoundIndexSingleCutoff(c->sound_index);
    FOR_LOOP(i, single_count) {
        edict_t const *ent = singles[i];
        if (ent->s.sound != c->sound_index) continue;
        if (Vector2_distance(&cam, &ent->s.origin2) > range) continue;
        if (G_IsRecalled(player, ent) || !G_SnapshotCanSeeEntity(player, ent)) continue;
        stackedRegion_t const spot = { .bounds = { ent->s.origin2, ent->s.origin2 }, .by_position = true,
            .positioned = true, .volume = G_SoundIndexVolume(c->sound_index), .cutoff = range };
        G_ConsiderBox(&best, cam, &spot, !(ent->s.flags & EF_SOUND_AMBIENT));
    }
    FOR_LOOP(i, region_count) {
        stackedRegion_t const *r = &regions[i];
        if (r->sound_index != c->sound_index) continue;
        G_ConsiderBox(&best, cam, r, false);
    }
    FOR_LOOP(i, MAX_WEATHER_EFFECTS) {
        gweather_t const *w = level.weather_effects + i;
        if (!w->inuse || !w->enabled) continue;
        cstring_t const label = G_WeatherAmbientLabel(w->effect_id);
        if (!label) continue;
        int const idx = G_ScenerySoundIndex(label);
        if (idx != c->sound_index) continue;
        UnitAckSounds_t const *row = G_KeyedSound(label);
        float const volume = row ? G_JassSoundGainForVolume(lroundf(row->Volume)) : 1.0f;
        float const cutoff = row && row->DistanceCutoff > 0.0f ? row->DistanceCutoff : STACKED_WEATHER_CUTOFF;
        bool const positioned = G_SoundRowHasFlag(row, "WANT3D");
        stackedRegion_t const weather = { .bounds = w->bounds, .by_position = true, .positioned = positioned,
            .volume = volume, .cutoff = cutoff };
        G_ConsiderBox(&best, cam, &weather, false);
    }
    float fade = c->fade[machine];
    if (best.in_range) {
        fade = MIN(1.0f, fade + (float)FRAMETIME / STACKED_FADE_IN_MS);
        c->volume[machine] = best.volume;
        c->origin[machine] = best.origin;
        c->positioned[machine] = best.positioned ? 1 : 0;
        c->effects[machine] = best.effects;
    } else if (fade > 0.0f) {
        fade = MAX(0.0f, fade - (float)FRAMETIME / STACKED_FADE_OUT_MS);
    }
    c->fade[machine] = fade;
}

void G_RunStackedAmbientSounds(void) {
    FOR_LOOP(i, STACKED_MAX_CARRIERS) carriers[i].touched = false;
    single_count = 0;
    FOR_LOOP(i, globals.num_edicts)
        if (G_IsSingleLoop(g_edicts + i)) singles[single_count++] = g_edicts + i;
    FOR_LOOP(i, single_count) {
        stackedCarrier_t *c = G_FindOrCreateCarrier(singles[i]->s.sound);
        if (!c) continue;
        c->touched = true;
    }
    FOR_LOOP(i, region_count) {
        if (regions[i].sound_index <= 0 || regions[i].sound_index >= MAX_SOUNDS) continue;
        stackedCarrier_t *c = G_FindOrCreateCarrier(regions[i].sound_index);
        if (c) c->touched = true;
    }
    FOR_LOOP(i, MAX_WEATHER_EFFECTS) {
        gweather_t const *w = level.weather_effects + i;
        if (!w->inuse || !w->enabled) continue;
        cstring_t const label = G_WeatherAmbientLabel(w->effect_id);
        if (!label) continue;
        int const idx = G_ScenerySoundIndex(label);
        if (idx <= 0 || idx >= MAX_SOUNDS) continue;
        stackedCarrier_t *c = G_FindOrCreateCarrier(idx);
        if (c) c->touched = true;
    }
    bool any_carrier = false;
    FOR_LOOP(i, STACKED_MAX_CARRIERS) if (carriers[i].inuse) { any_carrier = true; break; }
    if (!any_carrier) return;

    uint32_t seen_machines = 0;
    FOR_LOOP(i, game.max_clients) FOR_CLIENT_VIEWS(game.clients + i) {
        gameClient_t const *client = game.clients + i;
        uint32_t const machine = G_ClientMachine(client);
        if (machine >= STACKED_MAX_MACHINES) continue;
        seen_machines |= 1u << machine;
        vec2_t const cam = { client->ps.vieworigin.x, client->ps.vieworigin.y };
        FOR_LOOP(k, STACKED_MAX_CARRIERS)
            if (carriers[k].inuse) G_EvaluateCarrierForMachine(&carriers[k], machine, client->ps.number, cam);
    }
    FOR_LOOP(k, STACKED_MAX_CARRIERS) {
        stackedCarrier_t *c = &carriers[k];
        if (!c->inuse) continue;
        bool any_audible = false;
        FOR_LOOP(m, STACKED_MAX_MACHINES) {
            if (!(seen_machines & (1u << m))) c->fade[m] = 0.0f;
            if (c->fade[m] > 0.0f) any_audible = true;
        }
        if (!c->touched && !any_audible) {
            if (G_CarrierEdictAlive(c)) G_FreeEdict(c->ent);
            memset(c, 0, sizeof(*c));
            continue;
        }
        if (!G_CarrierEdictAlive(c)) {
            c->ent = G_Spawn();
            c->ent_spawn_time = c->ent ? c->ent->spawn_time : 0;
        }
        if (!c->ent) continue;
        c->ent->s.flags |= EF_SOUND_AMBIENT;
        c->ent->s.sound = any_audible ? (uint16_t)c->sound_index : 0;
    }
}

static stackedCarrier_t const *G_FindCarrierByEdict(edict_t const *ent) {
    if (!ent) return NULL;
    FOR_LOOP(i, STACKED_MAX_CARRIERS)
        if (carriers[i].inuse && carriers[i].ent == ent && carriers[i].ent_spawn_time == ent->spawn_time)
            return &carriers[i];
    return NULL;
}

bool G_IsStackedAmbientCarrier(edict_t const *ent) {
    return G_FindCarrierByEdict(ent) != NULL;
}

void G_CustomizeStackedAmbient(gameClient_t const *viewer, edict_t const *ent, entityState_t *state) {
    stackedCarrier_t const *c = G_FindCarrierByEdict(ent);
    if (!c) {
        if (G_IsSingleLoop(ent)) state->sound = 0;
        return;
    }
    uint32_t const machine = viewer ? G_ClientMachine(viewer) : STACKED_MAX_MACHINES;
    if (machine >= STACKED_MAX_MACHINES || c->fade[machine] <= 0.0f) {
        state->sound = 0;
        return;
    }
    float const gain = MAX(0.0f, MIN(1.0f, c->volume[machine] * c->fade[machine]));
    state->sound = (uint16_t)c->sound_index;
    state->sound_damp = (uint8_t)(255 - lrintf(gain * 255.0f));
    SET_FLAG(state->flags, EF_SOUND_AMBIENT, !c->effects[machine]);
    if (c->positioned[machine]) {
        state->flags &= ~EF_SOUND_EVERYWHERE;
        state->origin2 = c->origin[machine];
    } else {
        state->flags |= EF_SOUND_EVERYWHERE;
    }
}

bool G_WriteStackedSounds(FILE *f) {
    uint32_t const count = region_count;
    return SaveBytes(f, &count, sizeof(count)) &&
           (!count || SaveBytes(f, regions, count * sizeof(*regions)));
}

bool G_ReadStackedSounds(FILE *f) {
    uint32_t count = 0;
    if (regions) {
        gi.MemFree(regions);
        regions = NULL;
    }
    region_count = 0;
    region_cap = 0;
    memset(carriers, 0, sizeof(carriers));
    if (!LoadBytes(f, &count, sizeof(count)) || count > MAX_SAVE_STACKED_SOUNDS) return false;
    if (!count) return true;
    regions = gi.MemAlloc(count * sizeof(*regions));
    if (!regions) return false;
    region_cap = count;
    if (!LoadBytes(f, regions, count * sizeof(*regions))) {
        gi.MemFree(regions);
        regions = NULL;
        region_cap = 0;
        return false;
    }
    region_count = count;
    FOR_LOOP(i, region_count) {
        stackedRegion_t *r = &regions[i];
        r->file[sizeof(r->file) - 1] = '\0';
        r->label[sizeof(r->label) - 1] = '\0';
        if (!isfinite(r->bounds.min.x) || !isfinite(r->bounds.min.y) ||
            !isfinite(r->bounds.max.x) || !isfinite(r->bounds.max.y) ||
            !isfinite(r->volume) || !isfinite(r->cutoff) || r->cutoff <= 0.0f) {
            G_ResetStackedAmbientSounds();
            return false;
        }
        r->sound_index = G_ResolveRegionSoundIndex(r->file, r->label);
    }
    return true;
}
