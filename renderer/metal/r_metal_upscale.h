#ifndef r_metal_upscale_h
#define r_metal_upscale_h
#include <stdbool.h>

/* One texture scaled to the size of another by MetalFX; false where the Mac has none, and nothing was drawn. */
bool R_MetalUpscale(unsigned from, unsigned to);

#endif
