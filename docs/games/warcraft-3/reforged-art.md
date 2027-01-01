# Reforged Art

An option beyond 1.29.2. With `fs_reforged 1` the game draws units and buildings with the models and textures of the
player's own Warcraft III: Reforged install. It is off by default, and off changes nothing: no Reforged file is looked
up. The classic data is still needed for everything else.

The install is only read. No file of it is cached or downloaded, and none may be committed.

## The setting

**Reforged Graphics (after a restart)** under Options, Image Quality sets `fs_reforged`. The renderer loads a model
once, so a change shows from the next start. `fs_reforged_dir` names the folder of the install, the one with
`.build.info` in it. It starts as `/Applications/Warcraft III` on a Mac and `C:\Program Files (x86)\Warcraft III` on
Windows. On Linux it is empty and the player sets it. An install that cannot be opened is logged once and the game stays
classic.

The art is made for `r_lighting 1`. Classic lighting draws it without its surface maps.

## Which files stand in

| Asked for | With `fs_reforged 1` |
|---|---|
| A model under `Units\` or `Buildings\` | Reforged's file of that name, unless it draws nothing but particles of its own effect system (PopcornFX); then the classic one. A Wisp is such a model: its one mesh has a fully clear picture |
| A texture that a Reforged model names | Reforged's, else the classic one |
| Everything else | The classic file |

A map's own model or picture comes before Reforged's, as its author meant it.

Only the renderer asks for Reforged's files. It writes the prefix `_hd\` before the name (`R_ReforgedModelName`,
`MDLX_NameReforgedTexture`), and `FS_OpenReforgedFile` answers such a name. The server reads models too, for the length
of an animation and the time of a blow, and it gets the classic file. The rules, a save and a network game are therefore
the same with the option on or off, and two players may differ in it.

## Animation times

The game sends the time of an animation in the classic file. Reforged's file has other times and names: a Keeper of the
Grove's "Walk" at 20000 to 21200 ms is "Walk 1" at 3567 to 4133. `R_RetimeModel` reads the classic file's sequences when
the model loads and finds each one's counterpart. `R_RetimeEntities` translates the scene before anything reads a frame.

- Names are compared by their words in any order, without regard to case: "Alternate Stand - 1" is "Stand Alternate 1".
  A word of the classic name that the other lacks counts most, then one too many, then another number.
- An animation that plays once is stretched to the classic length, so a blow lands when the game says.
- A loop keeps about its own pace. It repeats within a classic loop or spans several of them (`mdxRetime_t`). An Altar of
  Kings stands for 10 s in Reforged and 1.7 s in the classic file, which is six laps, counted per entity from its
  snapshots (`Retime_Count`). A loop may also take another variant of the same animation when that one is nearer in
  length.
- An animation that Reforged's file lacks altogether shows the start of its first one. In the 339 unit and building
  models of Reign of Chaos that have a counterpart these are mostly portrait animations, which a unit never plays.

What the renderer plays by name, such as a portrait, is in the drawn file's own times already
(`renderEntity_t.own_frames`).

## What differs from Reforged

- Trees, doodads, ground, water, the HUD and the campaign are the classic ones.
- PopcornFX effects are the classic effects or missing.
- Attack animations keep the classic pace.

## Checks

`reforged_files.*` (commands) and `reforged_times.*` (renderer-model) run without an install. Pictures need one:

```sh
python3 tools/oww.py shot 'Maps\Campaign\Human02.w3m' --size 1280x720 -- +set fs_reforged 1 +set r_lighting 1
```
