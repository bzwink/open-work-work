# Environment Lighting

## Contract

The renderer consumes **evaluated** scene lights, not a title's authored source.

`ENVIRONLIGHT` in `common/shared.h` is the semantic sample: direction (toward the light),
directional color/intensity, ambient color/intensity, `type` (`RMODELLIGHTTYPE`), and `valid`.
Type `0` is omni, so presence is `valid`, not `type == 0`.

`viewDef_t` carries two samples:

- `terrainLight` — world/ground
- `entityLight` — models; when invalid, WC3 reuses `terrainLight`

`MODELLIGHTING` in `renderer/r_shader.h` remains the 8-slot shader pack. Convert with
`R_EnvironLightFromModel` / `R_LightingFromEnviron`. Do not put `MODELLIGHTING` on the wire.

## Data Flow

```text
game-owned config
  WC3: SetDayNightModels → CS_TERRAIN_LIGHT_MODEL / CS_ENTITY_LIGHT_MODEL
        |
        v
playerState.stats[UI_PLAYERSTAT_LIGHT_PHASE]   (normalized phase the world is lit at; 0 if unused)
        |
        v
client copies optional model handles + phase onto viewDef  (no game #ifdef)
        |
        v
R_SetupEnvironmentLighting()   (game hook in games/warcraft-3/renderer/r_game.c)
        |
        v
viewDef.terrainLight / entityLight
        |
        v
R_SetDefaultLighting / R_SetModelLighting
```

`client/cl_view.c` must not include a game header or compile-guard the clock slot.
PR #296 originally resolved `WC3_UI_PLAYERSTAT_TIME_PHASE` behind `#if !defined(WOW) && !defined(SC2)`;
that is the same shared-dispatcher mistake as camera `#ifdef WC3` (see
[server-selected-effects.md](server-selected-effects.md)).

## Configuration vs current conditions

| | Owner | Channel |
|---|---|---|
| Authored source (DNC MDX) | `games/warcraft-3/` | configstrings |
| Normalized day phase (the HUD clock) | server game module | `UI_PLAYERSTAT_ENV_PHASE` (`stats[16]`) |
| Phase the world is lit at | server game module | `UI_PLAYERSTAT_LIGHT_PHASE` (`stats[30]`); the clock's, or WC3's noon behind a dialog |
| Environment presentation variant | server game module | `UI_PLAYERSTAT_ENV_VARIANT` (`stats[23]`) |
| Evaluated sample | game renderer hook | `viewDef` `ENVIRONLIGHT` |

Keep the authored source game-owned; do not move it into a common config struct.
The shared object is the evaluated sample.

`UI_PLAYERSTAT_ENV_PHASE` occupies `stats[16]`, packed with cinematic portrait color in the
existing `stats[16]` `NFT_LONG`. It must not reuse slot 17 (`UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR`).
`UI_PLAYERSTAT_ENV_VARIANT` occupies `stats[23]`, transported by the already-declared `stats[22]`
`NFT_LONG`. It is presentation metadata, not a second lighting clock; WC3 uses it to choose the alternate
time-indicator sequence while the same normalized phase continues to drive DNC evaluation.

## PlayerState

Evaluated `ENVIRONLIGHT` is **not** on `playerState_t` yet. The 32-bit player-state field mask has
spare bits (`MSG_FIELD_COUNT(playerStateFields)` in `common/msg.c`); a new netField still needs an
explicit table entry. Lighting is world-global, and the WC3 evaluation source lives in the renderer
(MDX tracks). The portrait-present flag, `team`, `color`, and `race` pack as one `NFT_LONG`;
the full portrait model index is sent separately in `UI_PLAYERSTAT_CINEMATIC_PORTRAIT_MODEL`.

The interpolated quantity today is the phase stat at snapshot rate (10 Hz). The game renderer
samples authored tracks at that phase every render frame. Camera-style `lightstate[0/1]` lerp of
evaluated RGB waits on a 64-bit mask (or a packed `NFT_ENVLIGHT`) and must snap on explicit
`SetTimeOfDay` rather than smearing the jump.

## Game hooks

`R_SetupEnvironmentLighting` is declared in `renderer/r_game.h` and called from `R_RenderFrame`
after the view copy. The game fills `tr.viewDef.terrainLight` / `entityLight`:

| Game | Source |
|---|---|
| WC3 | sequence 0, first light of the DNC models, at `environmentPhase` |

`valid == 0` keeps each path's historical fallback.

## Omni lights

In a world without a valid environment sample, `MDLX_SetLighting` reserves the fixed sun and ambient before adding
local lights. Previously a single torch could take the sun's place and turn nearby models black on the side facing
away from it. Portraits and model-only views keep their own lighting rules. The [editor viewport](../editor/models.md)
supplies the map's day/night pair at noon when available.

1.29.2 also lights the ground with the omni lights of the models around it: Sheep Tag's five YOlb lightning bolts
turn its night dirt orange (#1351). Removing the bolts from `war3map.doo` darkened retail's ground to ours, and hiding
them with `SetDoodadAnimation(..., "hide", ...)` did not.

In 1.29.2, terrain omni lighting is per 8×8-tile chunk (`1024×1024` world units), not a single global camera-center
list (#2799). On a midnight `DNCLordaeron` map with fog disabled containing a 4×4 grid of 16 `TorchHumanOmni` at
`x,y ∈ {-450, -150, 150, 450}` (`x` inside `[-512, +512]`) beside a 3×3 grid of 9 `ElvenGuardMagicTower` with
`TorchHumanOmni` attached on `overhead` around `(-1600, 0)`, retail lit both the 9 towers on the left and the 3
right-edge torches simultaneously when panning between them, while showing a chunk-edge seam at `x = +512` once more
than 7 omni lights sat in one chunk (D3D8/GL2 8-light fixed-function hardware limit).

Open Work Work previously held at most 64 lights collected only from the *previous* view's drawn models and uploaded
one camera-nearest 7-light list for the entire terrain pass — so outer towers stayed dark, panning snapped lights off
when the emitter crossed the frustum edge, and adjacent groups starved each other. Now:

- `R_W3CollectSceneLights` (`games/warcraft-3/renderer/r_game.c`) pre-collects active omni lights from world entities
  and render attachments before `_W3M_DrawWorld` draws terrain (`MDLX_SceneLightsBeginView`), using a reach-padded
  frustum check (`R_OmniLightReachRadius`) so off-edge emitters still illuminate visible ground with zero 1-frame lag.
- `MDLX_SceneLightsAdd` holds up to `MDLX_SCENE_LIGHTS_MAX` (256) deduplicated omni lights per view, evicting the
  light farthest from the camera when full.
- `sd_default` carries `BZ_TERRAIN_LIGHT_MAX` (24) packed light slots via `R_SetTerrainLighting` (1 sun + up to 23
  omni lights per draw; ~120 vec4 uniforms with no `u_bones`, safely inside GLES3/WebGL2 minimums), while `sd_model`
  retains `BZ_MODEL_LIGHT_MAX` (8) alongside `u_bones`.
- `R_DrawGroundLayerLit` (`games/warcraft-3/renderer/w3m/r_war3map_ground.c`) and cliff rendering select the strongest
  omni lights reaching each visible 8×8-tile chunk AABB (`MDLX_SceneLightsForBox`, threshold `MDLX_TERRAIN_LIGHT_SHARE`
  = 0.005 via `R_OmniLightBoxShare`), keeping unlit chunks merged into single range draws. Building UberSplats sample
  their local omni lights through the game-neutral `R_SetSplatLighting` hook (`renderer/r_ents.c`).

Models take them too (#1421): 1.29.2 lights Sheep Tag's crates, fence and tower warm at night beside the bolts and
torches, where ours stayed grey. After the day/night light and its own light nodes, `MDLX_SetLighting` gives a world
model the last view's lights nearest its origin that light it by at least `MDLX_MODEL_LIGHT_SHARE` (0.02, by
`R_OmniLightShare`, the shader's falloff in C), skipping its own light again. Instanced batches are split by the lights
that reach their models (`MDLX_SceneLightSet`), so units round one fire still draw together. How many lights retail
gives one model, and whether a model with lights of its own also takes its neighbours', is not measured.

An omni light's share, in Classic and Enhanced alike (`BZ_OMNI_ATTEN_GLSL` in `renderer/r_enhanced.h`), is

    min(1, 0.39 * intensity * (AttenuationStart / d)^2) * N.L

with no cutoff at `AttenuationEnd`. It was fitted on Sheep Tag repacked with only the centre bolt in `war3map.doo`, run with the probe
`tools/parity/probes/sheep-terrain-light.j`: retail's added light was N.L near the
bolt and 75000 / d^2 beyond 280 units, still there at 575 units, and the same in 30 frames over the bolt's 300 ms
Stand, so its KLAI (30 at 333, 0 at 833, the next key past the sequence) is read as 30, as our key sampler does.
The gain 0.39 equals AttenuationStart / AttenuationEnd (80 / 200) of the one light measured; every stock light we
checked has those values, so the two rules are not told apart yet. The old falloff, 1 / (d / 64 + 1)^2 without the
intensity's reach, lit Sheep Tag's ground 2.5 times as far out.

## Particle lights

With Enhanced lighting, `r_glow_lights 1` turns on particle lights. They [default to off](../design/guidelines/additions-are-opt-out.md)
because the contributor measured 6–7 ms of extra GPU time per frame in a 140-unit battle on an M2 Max at 2560×1440.
`commands.particle_lights_are_opt_in` checks both switches. Recycled particles drop both their glow and unshaded
flags (`mdx_ui.a_recycled_particle_forgets_both_lighting_flags`). Most stock fires, missiles and spells have additive particles
and no light node, so they lit nothing. `R_ParticleGlows` (`renderer/r_particles.c`) adds up the living additive
particles of each emitter from size, opacity, colour and the mean colour of their texture. `R_W3CollectGlowLights` merges
emitters within 128 units into one omni light. A model that has a light of its own is left out.

- Emitters join by id and by where they stand (`R_MergeGlows`), so the same ones share a light in every frame.
- Water spray and wakes give no light. `MDLX_IsWaterEmitter` checks stock model and texture names without regard to case.
  The 80-byte `MODL` name can fill the field. `bz_strncasestr` stops there so a match in the animation filename
  cannot put a spell in the water group. Texture paths have a terminator. Both searches work without GNU `strcasestr`,
  which stopped the Ubuntu 22.04 and Emscripten 4.0.21 builds. Reproduce with `make web-warcraft3-engine` and
  `python3 tools/oww.py test renderer-model 'renderer_model.a_full_model_name*'`.
- The light follows the particles, so a missile's light flies with it and a blast fades out with its last sparks.
- `rModelLight_t.cut` ends such a light near 540 units. Each one costs the pixels and the models it reaches.
- `enh_lighting` adds local lights again over the knee (`ENH_LOCAL`), or daylight would hide them. This brightens the
  stock torches of Enhanced lighting too. Classic lighting is unchanged.
- `r_flicker 1` lets warm lights waver. It is off by default.

## Fire shadows

`r_fire_shadows 1` lets the four strongest local lights near the middle of the view cast shadows, with Enhanced
lighting and `r_unit_shadows 2` (`games/warcraft-3/renderer/r_local_shadow.c`). It is off by default. `r_glow_lights 1`
adds the fires and spells whose model has no light.

- Each light looks straight down with a very wide view into a 512 texel tile of one depth texture. `enh_local_shadow`
  reads it. What stands level with the light or above casts nothing.
- Only draws a casting light reaches use the shader that reads the shadows (`R_SelectFireShader`). In the shared shader
  it cost every pixel, also with the setting off.
- A light keeps its tile from frame to frame, and its shadows fade in and out over a quarter of a second.
- `R_LocalShadowMisses` skips models beyond the light's reach, `R_LocalShadowSource` the model the light comes from.

## Known Pitfalls

- Do not put MDX model handles on `viewDef` as the lighting contract. They are WC3 sampling
  inputs. Draw paths read `ENVIRONLIGHT`.
- Midnight wrap: do not lerp phase 0.99→0.01 without wrap handling; that flashes midday.
- HUD clock sprites bind to `UI_PLAYERSTAT_ENV_PHASE`. That slot is a clock, not a light.
- A HUD clock may also bind its explicit `#N` sequence through `UIFLAG_SPRITE_STAT_SEQUENCE` and
  `UI_PLAYERSTAT_ENV_VARIANT`; do not derive lighting phase from the variant.

## Verification

```bash
build/bin/openwarcraft3 +dedicated 1 +test 'wc3_time.*'
make test-renderer-model
```

`renderer_shader.environ_light_converts_to_model_lighting` locks the sample↔shader conversion
and the distinct `stats[16]` / `stats[17]` slots. Runtime: terrain and units follow dusk/night/dawn
continuously; `SuspendTimeOfDay(true)` freezes both clock and lighting; maps without DNC models
keep the legacy fixed sun.

## See Also

- [Shared model shader contracts](model-shader.md)
- [Sky models and `CS_SKY`](skybox-and-cs-sky.md)
- [Client configstrings and view](client.md)
- [WC3 time of day](../games/warcraft-3/time-of-day.md)
