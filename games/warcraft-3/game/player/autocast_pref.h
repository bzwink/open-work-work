#ifndef PLAYER_AUTOCAST_PREF_H
#define PLAYER_AUTOCAST_PREF_H

/* "Automatic abilities start switched on" (player/autocast_pref.c, "userinfo cl_autocast_on";
 * docs/games/warcraft-3/autocast.md#switched-on-from-the-start). */

#include "g_local.h"

void G_SetAutocastOn(edict_t const *clent, bool on);
void G_ForgetAutocastPref(uint32_t machine);
void G_KeepAutocastChoice(edict_t *ent, bool on); /* a player's click or an order switched an autocast of `ent` */
void G_SwitchAutocastsOn(void); /* each frame, before the units think */

#endif
