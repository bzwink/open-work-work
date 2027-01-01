#ifdef BZ_TESTS
/*
 * t_stacked_ambient_sound.c — stacked sound regions (RegisterStackedSound / UnregisterStackedSound) and
 * Weather.slk AmbientSound loops (#3460).
 *
 * Campaign rivers, lakes and shores register many regions onto one sound handle with RegisterStackedSound;
 * rain and snow weather effects name an AmbienceSounds.slk row in TerrainArt\Weather.slk's AmbientSound
 * column. Measured in 1.29.2: overlapping regions stack into one loop per sound, fade in over ~1.5 s when
 * the viewer's camera is within DistanceCutoff of the nearest rectangle's edge, pan toward the nearest region
 * when 3D, fade out over ~1.0 s when the camera leaves range or the region/weather ends, stay per-viewer,
 * and survive save/load.
 */
#include "test.h"
#include "t_utils.h"
#include "../core/map_media.h"
#include "../audio/stacked_sound.h"
#include "../g_minimap_markers.h"

bool run_test_jass(cstring_t src);
void reset_entities(void);
void setup_test_world(void);
slkTestData_t *parse_slk_string(char const *);
void free_slk_rows(slkTestData_t *);
bool WriteGame(cstring_t filename);
bool ReadGame(cstring_t filename);

#define SS_LAKE 81
#define SS_STREAM 82
#define SS_RAIN 83
#define SS_WIND 84

typedef struct {
    slkTestData_t *rows, *old;
    gameTestMedia_t media;
    bool ok;
} stackedFix_t;

static int ss_sound_index_plain(cstring_t path) {
    if (!path) return 0;
    if (!strcasecmp(path, "Sound\\Ambient\\DoodadEffects\\WaterLakeLoop1.wav")) return SS_LAKE;
    if (!strcasecmp(path, "Sound\\Ambient\\DoodadEffects\\WaterStreamLoop1.wav")) return SS_STREAM;
    if (!strcasecmp(path, "Sound\\Ambient\\RainAmbience.wav")) return SS_RAIN;
    if (!strcasecmp(path, "Sound\\Ambient\\WindLoopStereo.wav")) return SS_WIND;
    return 0;
}

static int ss_sound_index(cstring_t path, cstring_t alias) {
    (void)alias;
    return ss_sound_index_plain(path);
}

static void ss_set_camera(uint32_t player, float x, float y) {
    gameClient_t *cl = G_GetPlayerClientByNumber(player);
    cl->camera.state.position = (vec2_t){ x, y };
    cl->camera.old_state.position = (vec2_t){ x, y };
    cl->camera.start_time = cl->camera.end_time = G_Time();
    cl->camera.pan.active = false;
    cl->ps.vieworigin = (vec3_t){ x, y, 0.0f };
}

static void ss_step(uint32_t frames) {
    level.started = level.scriptsConfigured = level.scriptsStarted = true;
    FOR_LOOP(i, frames) globals.RunFrame();
    level.started = level.scriptsConfigured = level.scriptsStarted = false;
}

static edict_t *ss_find_carrier(uint16_t sound_index, uint32_t *count) {
    edict_t *found = NULL;
    uint32_t n = 0;
    FILTER_EDICTS(e, e->inuse && e->s.sound == sound_index && (e->s.flags & EF_SOUND_AMBIENT) &&
                     !(e->s.flags & EF_SOUND_EVERYWHERE) && e->s.model == 0) {
        found = e;
        n++;
    }
    if (count) *count = n;
    return found;
}

static bool ss_viewer_state(uint32_t player, uint16_t sound_index, entityState_t *out, uint32_t *matches) {
    bool found = false;
    uint32_t n = 0;
    FILTER_EDICTS(e, e->inuse && e->s.model == 0) {
        entityState_t state = e->s;
        globals.CustomizeEntity(player, e, &state);
        if (state.sound == sound_index) {
            if (!found && out) *out = state;
            found = true;
            n++;
        }
    }
    if (matches) *matches = n;
    return found;
}

static void ss_setup(stackedFix_t *fix, cstring_t script) {
    static char const ambience[] =
        "ID;PWXL;N;E\n"
        "B;X7;Y5;D0\n"
        "C;Y1;X1;K\"SoundName\"\nC;Y1;X2;K\"FileNames\"\nC;Y1;X3;K\"DirectoryBase\"\n"
        "C;Y1;X4;K\"Volume\"\nC;Y1;X5;K\"Channel\"\nC;Y1;X6;K\"Flags\"\nC;Y1;X7;K\"DistanceCutoff\"\n"
        "C;Y2;X1;K\"LakeLoop\"\nC;Y2;X2;K\"WaterLakeLoop1.wav\"\nC;Y2;X3;K\"Sound\\Ambient\\DoodadEffects\"\n"
        "C;Y2;X4;K120\nC;Y2;X5;K\"10\"\nC;Y2;X6;K\"WANT3D,LOOPING\"\nC;Y2;X7;K900\n"
        "C;Y3;X1;K\"StreamLoop\"\nC;Y3;X2;K\"WaterStreamLoop1.wav\"\nC;Y3;X3;K\"Sound\\Ambient\\DoodadEffects\"\n"
        "C;Y3;X4;K80\nC;Y3;X5;K\"10\"\nC;Y3;X6;K\"WANT3D,LOOPING\"\nC;Y3;X7;K900\n"
        "C;Y4;X1;K\"AmbientSoundRain\"\nC;Y4;X2;K\"RainAmbience.wav\"\nC;Y4;X3;K\"Sound\\Ambient\"\n"
        "C;Y4;X4;K105\nC;Y4;X5;K\"10\"\nC;Y4;X6;K\"CHANNELFULLPREEMPT,NODUPLICATES\"\nC;Y4;X7;K1000\n"
        "C;Y5;X1;K\"AmbientSoundTestWind\"\nC;Y5;X2;K\"WindLoopStereo.wav\"\nC;Y5;X3;K\"Sound\\Ambient\"\n"
        "C;Y5;X4;K50\nC;Y5;X5;K\"10\"\nC;Y5;X6;K\"CHANNELFULLPREEMPT,NODUPLICATES\"\nC;Y5;X7;K2500\n"
        "E\n";
    reset_entities();
    setup_test_world();
    fix->media = game_test_media;
    game_test_media.SoundIndex = ss_sound_index_plain;
    game_test_media.SoundIndexAlias = ss_sound_index;
    fix->rows = parse_slk_string(ambience);
    fix->old = G_SetSLKRows("AmbienceSounds", fix->rows);
    fix->ok = fix->old && run_test_jass(script);
}

static void ss_done(stackedFix_t *fix) {
    if (fix->old) G_SetSLKRows("AmbienceSounds", fix->old);
    free_slk_rows(fix->rows);
    G_SetWeatherSoundSLK(NULL);
    game_test_media = fix->media;
}

TEST(wc3_stacked_ambient_sound, stacked_regions_deduplicate_fade_pan_and_unregister) {
    static cstring_t const script =
        "globals\n"
        "  sound lake = null\n"
        "endglobals\n"
        "function unregister_lake takes nothing returns nothing\n"
        "  call SetSoundPosition(lake, -1500.0, 0.0, 0.0)\n"
        "  call UnregisterStackedSound(lake, true, 512.0, 512.0)\n"
        "  call UnregisterStackedSound(lake, true, 512.0, 512.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set lake = CreateSound(\"Sound\\\\Ambient\\\\DoodadEffects\\\\WaterLakeLoop1.wav\", true, true, true, 10, 10, \"DoodadsEAX\")\n"
        "  call SetSoundParamsFromLabel(lake, \"LakeLoop\")\n"
        "  call SetSoundPosition(lake, -1500.0, 0.0, 0.0)\n"
        "  call RegisterStackedSound(lake, true, 512.0, 512.0)\n"
        "  call RegisterStackedSound(lake, true, 512.0, 512.0)\n"
        "endfunction\n";
    stackedFix_t fix;
    entityState_t state0, state1;
    uint32_t matches0 = 0, matches1 = 0, carriers = 0;

    ss_setup(&fix, script);
    T_ASSERT(fix.ok);
    ss_set_camera(0, -1500.0f, 0.0f); /* inside rect [-1756..-1244, -256..256] */
    ss_set_camera(1, 2000.0f, 0.0f);  /* far outside DistanceCutoff=900 */

    /* After 2 frames (~0.2 s), player 0 is fading in on ONE carrier; player 1 hears nothing. */
    ss_step(2);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_EQ(matches0, 1u);
    T_ASSERT(state0.flags & EF_SOUND_AMBIENT);
    T_ASSERT(!(state0.flags & EF_SOUND_EVERYWHERE));
    T_ASSERT(state0.sound_damp > 150 && state0.sound_damp < 255);
    T_ASSERT(!ss_viewer_state(1, SS_LAKE, &state1, &matches1));
    T_EQ(matches1, 0u);
    edict_t *carrier = ss_find_carrier(SS_LAKE, &carriers);
    T_NOT_NULL(carrier);
    T_EQ(carriers, 1u);
    if (carrier) {
        T_ASSERT(G_SnapshotCanSeeEntity(0, carrier));
        T_ASSERT(G_IsSnapshotPriorityEntity(0, carrier));
    }

    /* After 20 frames (2.0 s total), fade-in finishes near authored LakeLoop level (120/127 -> damp ~14). */
    ss_step(18);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_EQ(matches0, 1u);
    T_ASSERT(state0.sound_damp <= 20);
    T_ASSERT(fabsf(state0.origin2.x - (-1500.0f)) < 1.0f);

    /* Move player 0 to -900 (edge dist 344 <= 900): still audible, origin2 clamped to right edge (-1244, 0). */
    ss_set_camera(0, -900.0f, 0.0f);
    ss_step(2);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_ASSERT(state0.sound_damp <= 20);
    T_ASSERT(fabsf(state0.origin2.x - (-1244.0f)) < 1.0f);

    /* Move player 0 to -300 (edge dist 944 > 900): fades out over ~1.0 s and stops. */
    ss_set_camera(0, -300.0f, 0.0f);
    ss_step(5);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_ASSERT(state0.sound_damp > 80 && state0.sound_damp < 255);
    ss_step(8);
    T_ASSERT(!ss_viewer_state(0, SS_LAKE, &state0, &matches0));

    /* Return inside, settle, then unregister both regions: fades out and stops. */
    ss_set_camera(0, -1500.0f, 0.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_ASSERT(state0.sound_damp <= 20);
    jass_callbyname(level.vm, "unregister_lake", false);
    ss_step(5);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    T_ASSERT(state0.sound_damp > 80);
    ss_step(8);
    T_ASSERT(!ss_viewer_state(0, SS_LAKE, &state0, &matches0));
    ss_done(&fix);
}

TEST(wc3_stacked_ambient_sound, stacked_regions_survive_save_and_load) {
    static cstring_t const script =
        "globals\n"
        "  sound stream = null\n"
        "endglobals\n"
        "function unregister_stream takes nothing returns nothing\n"
        "  call SetSoundPosition(stream, 600.0, 400.0, 0.0)\n"
        "  call UnregisterStackedSound(stream, true, 512.0, 512.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set stream = CreateSound(\"Sound\\\\Ambient\\\\DoodadEffects\\\\WaterStreamLoop1.wav\", true, true, true, 10, 10, \"DoodadsEAX\")\n"
        "  call SetSoundParamsFromLabel(stream, \"StreamLoop\")\n"
        "  call SetSoundPosition(stream, 600.0, 400.0, 0.0)\n"
        "  call RegisterStackedSound(stream, true, 512.0, 512.0)\n"
        "endfunction\n";
    cstring_t const filename = Test_TempPath("wc3-stacked-sound.sav");
    stackedFix_t fix;
    entityState_t state;
    uint32_t matches = 0;

    ss_setup(&fix, script);
    T_ASSERT(fix.ok);
    ss_set_camera(0, 600.0f, 400.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_STREAM, &state, &matches));
    T_ASSERT(WriteGame(filename));

    /* Unregister in live memory, then reload save: region comes back and plays again. */
    jass_callbyname(level.vm, "unregister_stream", false);
    ss_step(15);
    T_ASSERT(!ss_viewer_state(0, SS_STREAM, &state, &matches));

    T_ASSERT(ReadGame(filename));
    ss_set_camera(0, 600.0f, 400.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_STREAM, &state, &matches));
    T_EQ(matches, 1u);
    T_ASSERT(state.flags & EF_SOUND_AMBIENT);
    /* Restored JASS handle can still unregister the restored region. */
    jass_callbyname(level.vm, "unregister_stream", false);
    ss_step(15);
    T_ASSERT(!ss_viewer_state(0, SS_STREAM, &state, &matches));
    remove(filename);
    ss_done(&fix);
}

TEST(wc3_stacked_ambient_sound, weather_ambient_sound_stacks_fades_and_survives_save) {
    static char const weather_slk[] =
        "ID;PWXL;N;E\n"
        "B;X2;Y4;D0\n"
        "C;Y1;X1;K\"effectID\"\nC;Y1;X2;K\"AmbientSound\"\n"
        "C;Y2;X1;K\"RAhr\"\nC;Y2;X2;K\"AmbientSoundRain\"\n"
        "C;Y3;X1;K\"RLhr\"\nC;Y3;X2;K\"AmbientSoundRain\"\n"
        "C;Y4;X1;K\"SNhs\"\nC;Y4;X2;K\"AmbientSoundTestWind\"\n"
        "E\n";
    static cstring_t const script =
        "globals\n"
        "  weathereffect rain1 = null\n"
        "  weathereffect rain2 = null\n"
        "  weathereffect snow = null\n"
        "endglobals\n"
        "function disable_rain takes nothing returns nothing\n"
        "  call EnableWeatherEffect(rain1, false)\n"
        "  call EnableWeatherEffect(rain2, false)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set rain1 = AddWeatherEffect(Rect(-1756.0, -256.0, -1244.0, 256.0), 'RAhr')\n"
        "  set rain2 = AddWeatherEffect(Rect(-1756.0, -256.0, -1244.0, 256.0), 'RLhr')\n"
        "  set snow = AddWeatherEffect(Rect(2000.0, -256.0, 2512.0, 256.0), 'SNhs')\n"
        "  call EnableWeatherEffect(rain1, true)\n"
        "  call EnableWeatherEffect(rain2, true)\n"
        "  call EnableWeatherEffect(snow, true)\n"
        "endfunction\n";
    cstring_t const filename = Test_TempPath("wc3-weather-sound.sav");
    stackedFix_t fix;
    entityState_t state;
    uint32_t matches = 0;

    ss_setup(&fix, script);
    T_ASSERT(fix.ok);
    G_SetWeatherSoundSLK(weather_slk);
    ss_set_camera(0, -1500.0f, 0.0f); /* inside rain1 + rain2 */
    ss_set_camera(1, 2200.0f, 0.0f);  /* inside snow */

    /* Two rain effects share one non-positional ambient carrier; player 1 hears snow wind instead. */
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_EQ(matches, 1u);
    T_ASSERT(state.flags & EF_SOUND_AMBIENT);
    T_ASSERT(state.flags & EF_SOUND_EVERYWHERE);
    /* AmbientSoundRain Volume=105 -> G_JassSoundGainForVolume(105) ~ 0.547 -> damp ~ 116. */
    T_ASSERT(state.sound_damp >= 100 && state.sound_damp <= 130);
    T_ASSERT(!ss_viewer_state(0, SS_WIND, &state, &matches));
    T_ASSERT(ss_viewer_state(1, SS_WIND, &state, &matches));
    T_ASSERT(state.flags & EF_SOUND_EVERYWHERE);
    T_ASSERT(!ss_viewer_state(1, SS_RAIN, &state, &matches));

    /* Moving outside rain's DistanceCutoff (1000) fades it out and stops it. */
    ss_set_camera(0, 0.0f, 0.0f); /* edge dist 1244 > 1000 */
    ss_step(5);
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_ASSERT(state.sound_damp > 150);
    ss_step(8);
    T_ASSERT(!ss_viewer_state(0, SS_RAIN, &state, &matches));

    /* Return inside, save, disable rain, reload: rain resumes from saved weather_effects. */
    ss_set_camera(0, -1500.0f, 0.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_ASSERT(WriteGame(filename));

    jass_callbyname(level.vm, "disable_rain", false);
    ss_step(15);
    T_ASSERT(!ss_viewer_state(0, SS_RAIN, &state, &matches));

    T_ASSERT(ReadGame(filename));
    G_SetWeatherSoundSLK(weather_slk);
    ss_set_camera(0, -1500.0f, 0.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_EQ(matches, 1u);
    remove(filename);
    ss_done(&fix);
}

static edict_t *ss_waterfall(float x, float y) {
    edict_t *ent = alloc_test_unit(MAKEFOURCC('Z', 'Z', 'w', 'f'), x, y);
    ent->svflags = SVF_STATIC_SCENERY;
    ent->s.flags |= EF_SOUND_AMBIENT;
    ent->s.sound = (uint16_t)G_ScenerySoundIndex("AmbientSoundRain"); /* the fixture's row with NODUPLICATES and 1000 */
    return ent;
}

/* Every waterfall of a river played its own loop up to 3000 away, and ten of them drowned a movie's voices. */
TEST(wc3_stacked_ambient_sound, doodads_of_one_loop_play_it_once_from_the_nearest) {
    stackedFix_t fix;
    entityState_t state = { 0 };
    uint32_t matches = 0;
    ss_setup(&fix, "function main takes nothing returns nothing\nendfunction\n");
    T_ASSERT(fix.ok);
    edict_t *const falls[] = { ss_waterfall(300, 0), ss_waterfall(700, 0), ss_waterfall(1900, 0) };
    ss_set_camera(0, 0, 0);
    ss_step(20);
    FOR_LOOP(i, 3) {
        entityState_t own = falls[i]->s;
        globals.CustomizeEntity(0, falls[i], &own);
        T_EQ(own.sound, 0);
        T_EQ(falls[i]->s.sound, SS_RAIN);
    }
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_EQ(matches, 1);
    T_FEQ(state.origin2.x, 300.0f, 0.1f);
    T_FEQ((255 - state.sound_damp) / 255.0f, 105.0f / 127.0f, 0.01f);
    /* 1400 from the second and 1200 from the last: past the row's 1000, it fades out. */
    ss_set_camera(0, 1300, 1050);
    ss_step(20);
    T_ASSERT(!ss_viewer_state(0, SS_RAIN, NULL, &matches));
    ss_done(&fix);
}

/* Custom maps can use the same loop for scenery and construction. Each camera hears the nearer source on its own bus. */
TEST(wc3_stacked_ambient_sound, the_nearest_source_selects_the_volume_slider_for_each_viewer) {
    stackedFix_t fix;
    entityState_t state;
    uint32_t matches;
    ss_setup(&fix, "function main takes nothing returns nothing\nendfunction\n");
    T_ASSERT(fix.ok);
    ss_waterfall(100, 0);
    edict_t *site = alloc_test_unit(MAKEFOURCC('Z', 'Z', 'b', 'd'), 800, 0);
    site->svflags |= SVF_MONSTER;
    site->s.flags |= EF_BUILDING;
    site->s.sound = SS_RAIN;
    ss_set_camera(0, 0, 0);
    ss_set_camera(1, 900, 0);
    ss_step(20);
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_EQ(matches, 1u);
    T_FEQ(state.origin2.x, 100, 0.1f);
    T_ASSERT(state.flags & EF_SOUND_AMBIENT);
    T_ASSERT(ss_viewer_state(1, SS_RAIN, &state, &matches));
    T_EQ(matches, 1u);
    T_FEQ(state.origin2.x, 800, 0.1f);
    T_ASSERT(!(state.flags & EF_SOUND_AMBIENT));
    site->s.sound = 0;
    ss_step(1);
    T_ASSERT(ss_viewer_state(1, SS_RAIN, &state, &matches));
    T_ASSERT(state.flags & EF_SOUND_AMBIENT);
    ss_done(&fix);
}

/* Five Ancient Protectors going up at once played five construction loops. */
TEST(wc3_stacked_ambient_sound, buildings_of_one_construction_loop_play_it_once_as_an_effect) {
    stackedFix_t fix;
    entityState_t state = { 0 };
    uint32_t matches = 0;
    edict_t *sites[3];
    ss_setup(&fix, "function main takes nothing returns nothing\nendfunction\n");
    T_ASSERT(fix.ok);
    FOR_LOOP(i, 3) {
        sites[i] = alloc_test_unit(MAKEFOURCC('Z', 'Z', 'b', 'd'), 200 + 300 * i, 0);
        sites[i]->svflags |= SVF_MONSTER;
        sites[i]->s.flags |= EF_BUILDING;
        T_ASSERT(G_UnitIsStructure(sites[i]));
        sites[i]->s.sound = (uint16_t)G_ScenerySoundIndex("AmbientSoundRain");
    }
    ss_set_camera(0, 0, 0);
    ss_step(20);
    FOR_LOOP(i, 3) {
        entityState_t own = sites[i]->s;
        globals.CustomizeEntity(0, sites[i], &own);
        T_EQ(own.sound, 0);
    }
    T_ASSERT(ss_viewer_state(0, SS_RAIN, &state, &matches));
    T_EQ(matches, 1);
    T_FEQ(state.origin2.x, 200.0f, 0.1f);
    T_ASSERT(!(state.flags & EF_SOUND_AMBIENT));
    FOR_LOOP(i, 3) sites[i]->s.sound = 0;
    ss_step(20);
    T_ASSERT(!ss_viewer_state(0, SS_RAIN, NULL, &matches));
    ss_done(&fix);
}

TEST(wc3_stacked_ambient_sound, global_stacked_sound_and_custom_cutoff) {
    static cstring_t const script =
        "globals\n"
        "  sound global_s = null\n"
        "  sound short_s = null\n"
        "endglobals\n"
        "function unregister_global takes nothing returns nothing\n"
        "  call UnregisterStackedSound(global_s, false, 0.0, 0.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set global_s = CreateSound(\"Sound\\\\Ambient\\\\WindLoopStereo.wav\", true, false, true, 10, 10, \"DefaultEAXON\")\n"
        "  call RegisterStackedSound(global_s, false, 0.0, 0.0)\n"
        "  set short_s = CreateSound(\"Sound\\\\Ambient\\\\DoodadEffects\\\\WaterLakeLoop1.wav\", true, true, true, 10, 10, \"DoodadsEAX\")\n"
        "  call SetSoundDistanceCutoff(short_s, 300.0)\n"
        "  call SetSoundPosition(short_s, 0.0, 0.0, 0.0)\n"
        "  call RegisterStackedSound(short_s, true, 200.0, 200.0)\n"
        "endfunction\n";
    stackedFix_t fix;
    entityState_t state;
    uint32_t matches = 0;

    ss_setup(&fix, script);
    T_ASSERT(fix.ok);
    /* Far away: global stacked sound still plays everywhere; short_s (cutoff 300 from edge 100 -> 400) does not. */
    ss_set_camera(0, 500.0f, 0.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_WIND, &state, &matches));
    T_ASSERT(state.flags & EF_SOUND_EVERYWHERE);
    T_ASSERT(!ss_viewer_state(0, SS_LAKE, &state, &matches));

    /* Within custom cutoff (edge dist 250 <= 300): short_s fades in. */
    ss_set_camera(0, 350.0f, 0.0f);
    ss_step(16);
    T_ASSERT(ss_viewer_state(0, SS_LAKE, &state, &matches));

    /* Unregister global stacked sound with byPosition=false: fades out and stops. */
    jass_callbyname(level.vm, "unregister_global", false);
    ss_step(15);
    T_ASSERT(!ss_viewer_state(0, SS_WIND, &state, &matches));
    ss_done(&fix);
}

/* NightElf06Interlude gives a line of speech a place on the map and registers it there. */
TEST(wc3_stacked_ambient_sound, a_line_of_speech_is_no_ambience_and_has_no_place) {
    static cstring_t const script =
        "globals\n"
        "  sound line = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set line = CreateSound(\"Sound\\\\Ambient\\\\WindLoopStereo.wav\", false, false, false, 10, 10, \"\")\n"
        "  call SetSoundPosition(line, 4576.0, 4496.0, 520.6)\n"
        "  call RegisterStackedSound(line, true, 64.0, 992.0)\n"
        "endfunction\n";
    stackedFix_t fix;
    entityState_t state;
    uint32_t matches = 0;
    jassSoundPlayback_t playback;
    gsound_t line = { .volume = 1.0f, .attached_entity = -1 };

    ss_setup(&fix, script);
    T_ASSERT(fix.ok);
    ss_set_camera(0, 4576.0f, 4496.0f);
    ss_step(16);
    T_ASSERT(!ss_viewer_state(0, SS_WIND, &state, &matches));
    ss_done(&fix);

    G_JassSoundSetPosition(&line, &MAKE(vec3_t, 4576.0f, 4496.0f, 520.6f));
    G_JassSoundPlayback(&line, &playback);
    T_ASSERT(!playback.positioned);
    line.is3D = true;
    G_JassSoundPlayback(&line, &playback);
    T_ASSERT(playback.positioned);
}

#endif
