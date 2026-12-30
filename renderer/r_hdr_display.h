#ifndef r_hdr_display_h
#define r_hdr_display_h

#include <stdbool.h>
#include <SDL2/SDL.h>

/* Platform boundary for a drawable brighter than white. Zero peak always means present the normal SDR frame.
 * R_HDR_OUTPUT_GLSL turns nits into what the drawable takes: PQ / Rec.2020, or on the Mac multiples of its SDR white. */
#ifdef BZ_HDR_METAL
#define R_HDR_NEEDS "a display with headroom and MSAA off"
#define R_HDR_SPACE "extended linear"
#define R_HDR_WHITE 100 // nits; the screen's brightness sets the real white, so only peak / white matters
#define R_HDR_OUTPUT_GLSL "vec4 hdr_output(vec3 nits) { return vec4(nits / u_nits.x, 1.0); }\n"
#else
#define R_HDR_NEEDS "native Wayland, desktop GL and MSAA off"
#define R_HDR_SPACE "Rec.2020 PQ"
#define R_HDR_OUTPUT_GLSL "vec4 hdr_output(vec3 nits) { return vec4(hdr_pq(nits), 1.0); }\n"
#endif

#if defined(BZ_HDR_METAL) || (defined(BZ_HDR_WAYLAND) && defined(SDL_VIDEO_DRIVER_WAYLAND))
bool R_HDRRequest10(void);
void R_HDRDisplayInit(SDL_Window *window);
float R_HDRDisplayPeak(void);
void R_HDRSignal(bool enabled);
void R_HDRDisplayShutdown(void);
#else
static inline bool R_HDRRequest10(void) { return false; }
static inline void R_HDRDisplayInit(SDL_Window *window) { (void)window; }
static inline float R_HDRDisplayPeak(void) { return 0; }
static inline void R_HDRSignal(bool enabled) { (void)enabled; }
static inline void R_HDRDisplayShutdown(void) {}
#endif

#endif
