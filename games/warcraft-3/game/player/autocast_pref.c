/* autocast_pref.c: "Automatic abilities start switched on", beyond 1.29.2 and off until a player chooses it. There a
 * worker's Repair, a Moon Well's Replenish and a Hero's arrows wait for a right-click on every new unit. With the option
 * the game switches on what a unit can cast by itself, whenever it came by it: made, learned, researched or loaded with a
 * save. The choice is kept by machine (core/machine.h) and never saved, as the client sends it before each begin. */
#include "player/autocast_pref.h"
#include "core/machine.h"
#include "skills/s_skills.h"
#include "skills/s_form_autocast.h"

#define AUTOCAST_PREF_PERIOD 10 // frames between two looks at the units; a second, short beside the 3 s autocast scan

static uint32_t autocast_on_machines; /* bit per machine (G_ClientViewBit) with cl_autocast_on */

/* "userinfo cl_autocast_on <0|1>". Off again leaves the units as they are. */
void G_SetAutocastOn(edict_t const *clent, bool on) {
    uint32_t const bit = G_ClientViewBit(clent->client);
    autocast_on_machines = on ? autocast_on_machines | bit : autocast_on_machines & ~bit;
}

void G_ForgetAutocastPref(uint32_t machine) { autocast_on_machines &= ~(1u << machine); }

/* A switch somebody turned off stays off, also in a save, where aiflags is kept. */
void G_KeepAutocastChoice(edict_t *ent, bool on) {
    ent->aiflags = on ? ent->aiflags & ~AI_AUTOCAST_LEFT_OFF : ent->aiflags | AI_AUTOCAST_LEFT_OFF;
}

/* Kaboom! and Unstable Concoction give up the unit that casts them, so they wait for the player's own word. */
static bool autocast_spends_unit(uint32_t code) {
    uint32_t const base = G_AbilityCode(code);
    return base == MAKEFOURCC('A','s','d','s') || base == MAKEFOURCC('A','u','c','o');
}

static bool autocast_switch_on(edict_t *ent, uint32_t code) {
    return code && !autocast_spends_unit(code) && G_UnitAbilityLevel(ent, code) &&
        G_UnitAbilityResearchAvailable(ent, code) && G_SetUnitAutocast(ent, code, true);
}

/* A unit has one automatic ability at a time, so the first one it can use: its type's own default, those of its list in
 * their order, those a script added, a Hero's skills. */
static void autocast_start(edict_t *ent) {
    unitState_t const *state = ent->unit_state;
    if (autocast_switch_on(ent, S_UnitAutoAbility(ent))) return;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment)
            if (strlen(token) == 4 && autocast_switch_on(ent, FS_SLKKey(token))) return;
    }
    if (!state) return;
    FOR_LOOP(i, ARRAY_COUNT(state->overrides.added)) if (autocast_switch_on(ent, state->overrides.added[i])) return;
    FOR_LOOP(i, MAX_HERO_ABILITIES) if (state->ranks[i].level && autocast_switch_on(ent, state->ranks[i].code)) return;
}

void G_SwitchAutocastsOn(void) {
    uint32_t players = 0;
    if (!autocast_on_machines || level.framenum % AUTOCAST_PREF_PERIOD) return;
    FOR_LOOP(i, MIN((uint32_t)game.max_clients, (uint32_t)MAX_CLIENTS))
        if (autocast_on_machines & G_ClientSelectionMask(&game.clients[i])) players |= 1u << game.clients[i].ps.number;
    FILTER_EDICTS(ent, ent->inuse && (ent->svflags & SVF_MONSTER) && ent->data.UnitBalance && ent->s.player < MAX_PLAYERS &&
                  players & (1u << ent->s.player) && !M_IsDead(ent) && !G_GetConstruction(ent) &&
                  !(ent->aiflags & (AI_AUTOCAST_ACTIVE | AI_AUTOCAST_LEFT_OFF | AI_ILLUSION)))
        autocast_start(ent);
}
