/* casc.h - single files out of a local Warcraft III: Reforged install, read only. */
#ifndef CASC_H
#define CASC_H

#include "shared.h"

typedef struct casc_s casc_t;

/* NULL when dir holds no readable install. Reads are safe on any thread while it stays open. */
casc_t *Casc_Open(cstring_t dir);
void Casc_Close(casc_t *casc);
uint32_t Casc_Count(casc_t const *casc);
/* Names are the storage's own, such as "war3.w3mod:_hd.w3mod:units/human/footman/footman.mdx"; case and the kind of
 * slash do not matter. */
bool Casc_Has(casc_t const *casc, cstring_t name);
/* The caller frees the bytes with free(); one zero byte follows them. */
void *Casc_Read(casc_t const *casc, cstring_t name, uint32_t *size);

#endif
