/* HDR on the Mac (renderer/r_hdr_display.h): the window's layer takes values above 1, the display's SDR white. How far
 * above changes with the screen's brightness, so the peak is asked for as the game runs. */
#include "r_metal.h"
#include "../r_hdr_display.h"

#define MGL_HDR_POLL 250        // ms between looks at the display's headroom
#define MGL_HDR_STEP 0.1f       // share of a change taken per frame, so a new brightness setting does not jump
#define MGL_HDR_LEAST 1.01f     // multiple of white; keeps the tone curve valid when the screen has nothing to give

static struct {
    float room, target;
    uint64_t next;
    bool on;
} g_hdr;

/* The screen the window will open on is not known yet; the main one stands for it. */
bool R_HDRRequest10(void) {
    mgl.hdr = NSScreen.mainScreen.maximumPotentialExtendedDynamicRangeColorComponentValue > 1.0;
    return mgl.hdr;
}
static void Mgl_ColorSpace(CFStringRef name) {
    CGColorSpaceRef space = CGColorSpaceCreateWithName(name);
    mgl.layer.colorspace = space;
    CGColorSpaceRelease(space);
}
/* The headroom stays 1 until a layer asks for it, so ask before the first HDR frame. The game's colours are the
 * display's own without HDR, as its layer has no colour space; Display P3 keeps them on Apple's screens. */
void R_HDRDisplayInit(SDL_Window *window) {
    (void)window;
    mgl.layer.wantsExtendedDynamicRangeContent = YES;
    Mgl_ColorSpace(kCGColorSpaceExtendedDisplayP3);
    g_hdr.on = true;
    g_hdr.room = g_hdr.target = MGL_HDR_LEAST;
    g_hdr.next = 0;
}
float R_HDRDisplayPeak(void) {
    if (!g_hdr.on)
        return 0;
    if (SDL_GetTicks64() >= g_hdr.next) {
        NSScreen *screen = [(__bridge NSView *)mgl.view window].screen;
        g_hdr.target = MAX(MGL_HDR_LEAST, (float)screen.maximumExtendedDynamicRangeColorComponentValue);
        g_hdr.next = SDL_GetTicks64() + MGL_HDR_POLL;
        if (getenv("OWW_METAL_STATS"))
            fprintf(stderr, "Metal: HDR headroom %.2f\n", g_hdr.target);
    }
    g_hdr.room += (g_hdr.target - g_hdr.room) * MGL_HDR_STEP;
    return g_hdr.room * R_HDR_WHITE;
}
void R_HDRSignal(bool enabled) {
    if (g_hdr.on)
        Mgl_ColorSpace(enabled ? kCGColorSpaceExtendedLinearDisplayP3 : kCGColorSpaceExtendedDisplayP3);
}
void R_HDRDisplayShutdown(void) { g_hdr.on = false; }
