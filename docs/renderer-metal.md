# Metal On The Mac

Apple silicon builds draw with Metal by default (`GL_BACKEND=metal`). `make GL_BACKEND=gl` builds Apple's OpenGL there
instead; clean first, as for any [build variable](build-and-renderer-platforms.md#build-profiles).

## Contract

The renderer and the map editor keep their GL calls. `renderer/metal/` defines the GL 3.2 functions and the
`SDL_GL_*` window functions they use, and carries them out with Metal. The files are part of `librenderer`:

- No program or module links `OpenGL.framework`. The editor module links `librenderer` for its GL calls.
- A GL function the layer lacks fails the link by name. Add it to the file of its kind; do not link Apple's OpenGL.
- `librenderer` comes before SDL on the link line, so the executable gets its `SDL_GL_*` functions from there.
- `MSAA` has to be 0 and `GLSL` 150. A build with `MSAA`, or for an Intel Mac, gets `gl` by default.
- `test-renderer-model` and `test-renderer-frame` compile renderer sources without `librenderer`. They link Apple's
  OpenGL through `GL_LIBS`.

This is a layer under the GL calls and not a second renderer. The [frontend/backend split](renderer-backend.md) could
later call Metal directly.

## Files

| File in `renderer/metal/` | Contents |
|---|---|
| `r_metal.h`, `r_metal.m` | Shared state, command buffers, render passes, the pool of upload buffers |
| `r_metal_window.m` | `SDL_GL_*`: the Metal layer, showing a frame, vertical sync |
| `r_metal_draw.m` | Vertex arrays, pipelines, draw calls, clears, `glReadPixels` |
| `r_metal_buffer.m`, `r_metal_texture.m` | Buffers; textures, framebuffers, copies |
| `r_metal_hdr.m` | [HDR output](renderer-backend.md#hdr-output) |
| `r_metal_state.m` | Blend, depth, cull and scissor state, `glGet*` |
| `r_metal_program.m`, `r_metal_glsl.m` | Programs and uniforms; GLSL to Metal |
| `r_metal_upscale.m` | [MetalFX](video-and-graphics-options.md#post-processing) for `r_upscale 2` |

## Shaders

`r_metal_glsl.m` rewrites each GLSL program as Metal source when it is linked, and Metal compiles that. It covers what
the project's shaders use and is no general GLSL compiler. A uniform type it does not know, or source that Metal
refuses, fails `glLinkProgram` with the reason in the program log. Constructors Metal lacks go into `k_prelude`.

## Which way is up

GL's row 0 is the bottom row and Metal's is the top one. Framebuffer textures are drawn upside down, so that their
row 0 is GL's and sampling, copies and `glReadPixels` need no change. The window is drawn upright. The `Misc` buffer
gives a shader the sign, and the height that turns `gl_FragCoord.y`; `dFdy` changes its sign with it.

## Diagnostic workflow

- The log says `Metal: drawing on <chip>` and `GL_VERSION: 3.2 (Metal)`.
- `OWW_METAL_DUMP=<folder>` keeps the Metal source of every program.
- `OWW_METAL_STATS=1` prints how many frames were shown and dropped.
- `MTL_DEBUG_LAYER=1` turns on Apple's API validation.

## Verification

`make test-renderer-shadow-pixels` draws with the real shaders and compares pixels. It passes with both backends. It
needs a Mac with a display, so `make test-macos` does not include it.
