#ifndef WC3_HERO_LEVEL_H
#define WC3_HERO_LEVEL_H

#include "g_local.h"

/* WC3 uses the base columns and active Misc constants. realHP and realM are editor previews made
 * with stock constants, so they are only a fallback for rows without HP. */
static inline float G_HeroLifeAtStrength(edict_t const *unit, uint32_t strength) {
    UnitBalance_t const *balance = unit->data.UnitBalance;
    int32_t const start = balance->strength;
    float const per = game.constants.combatConstantsLoaded ? game.constants.strHitPointBonus : 25.0f;
    float const base = balance->baseHealth > 0 ? balance->baseHealth + start * per : balance->maxHealth;
    /* The base and the strength over it are rounded apart, as 1.29.2 measures: a Paladin at 75% has 488 of 650,
     * and ten more strength give 188 of 187.5 (676), not 675 of the whole 900. */
    return G_HandicapLife(unit, base) + G_HandicapLife(unit, ((int32_t)strength - start) * per);
}

static inline float G_HeroManaAtIntelligence(edict_t const *unit, uint32_t intelligence) {
    UnitBalance_t const *balance = unit->data.UnitBalance;
    int32_t const start = balance->intelligence;
    float const per = game.constants.combatConstantsLoaded ? game.constants.intManaBonus : 15.0f;
    float const base = balance->baseHealth > 0 ? balance->baseMana + start * per : balance->maxMana;
    return base + ((int32_t)intelligence - start) * per;
}

void G_HeroSetXPWithPresentation(edict_t *hero, uint32_t xp, bool show);
void G_HeroSetLevelWithPresentation(edict_t *hero, uint32_t level, bool show);
void G_HeroPresentLevelGain(edict_t *hero);

#endif
