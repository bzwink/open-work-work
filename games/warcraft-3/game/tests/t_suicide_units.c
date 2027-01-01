/* SuicideUnit and SuicideUnitEx send a unit away for good. n07_rainbow.ai, the Undead of Night Elf mission 7, sends a wave
 * and begins the next with InitAssaultGroup and SetCaptainHome in the same second. The units stayed in the attack
 * captain's group, who called them home from there, and three waves came as one. */
#ifdef BZ_TESTS
#include "t_captain_fixture.h"
#include "../ai/bot_spawn_guard.h"

#define SENT_AWAY 400.0f // distance; the enemies stand this far east of the captain's home and more

static botCaptain_t *sent_camp(int count) {
    capt_camp(count);
    capt_run(1000);
    return capt_captain();
}

/* The first member of the group, sent at CAPT_FOE. */
static edict_t *sent_one(void) {
    edict_t *unit = capt_captain()->units[0];
    T_ASSERT(G_BotSuicideUnits(&game.clients[CAPT_BOT].ps, 1, CAPT_FOOT, CAPT_FOE));
    return unit;
}

TEST(wc3_suicide_units, a_sent_wave_goes_on_while_the_next_one_forms) {
    player_t *player = &game.clients[CAPT_BOT].ps;
    botCaptain_t *captain = sent_camp(4);
    edict_t *foe = capt_idler(CAPT_BASE + 4 * SENT_AWAY, 0), *sent[2];
    FOR_LOOP(i, 2) sent[i] = sent_one();
    T_EQ(G_BotCaptainSize(captain), 2u);
    T_EQ(G_BotIgnoredUnits(player, CAPT_FOOT), 2u);
    G_BotInitAssault(player);
    G_BotSetCaptainHome(player, 3, CAPT_BASE - SENT_AWAY, 0);
    T_ASSERT(G_BotAddAssault(player, 2, CAPT_FOOT));
    T_ASSERT(!G_BotAddAssault(player, 1, CAPT_FOOT)); /* those on their way are not taken back */
    capt_run(4000);
    FOR_LOOP(i, 2) {
        T_EQ(sent[i]->goalentity, foe);
        T_ASSERT(sent[i]->s.origin2.x > CAPT_BASE + 2 * SENT_AWAY);
    }
    FOR_EACH_ARRAY(edict_t *, member, captain->units) T_ASSERT((*member)->s.origin2.x < CAPT_BASE + 100);
    G_BotShutdown();
}

TEST(wc3_suicide_units, only_as_many_go_as_asked_for) {
    player_t *player = &game.clients[CAPT_BOT].ps;
    botCaptain_t *captain = sent_camp(3);
    capt_idler(CAPT_BASE + 4 * SENT_AWAY, 0);
    T_ASSERT(G_BotSuicideUnits(player, 2, CAPT_FOOT, -1));
    T_EQ(G_BotCaptainSize(captain), 1u);
    T_ASSERT(!G_BotSuicideUnits(player, 2, CAPT_FOOT, -1));
    T_EQ(G_BotCaptainSize(captain), 0u);
    G_BotShutdown();
}

TEST(wc3_suicide_units, a_sent_unit_goes_for_the_next_enemy_once_the_first_is_dead) {
    sent_camp(1);
    edict_t *first = capt_idler(CAPT_BASE + SENT_AWAY, 0), *next = capt_idler(CAPT_BASE + 5 * SENT_AWAY, 0);
    first->health.value = 1;
    edict_t *unit = sent_one();
    capt_run(9000);
    T_ASSERT(!G_BotUnitAlive(first));
    T_EQ(unit->goalentity, next);
    T_ASSERT(unit->s.origin2.x > CAPT_BASE + SENT_AWAY);
    G_BotShutdown();
}

/* A Hero comes back at the altar with the same edict: his computer has him again. */
TEST(wc3_suicide_units, the_dead_are_forgotten) {
    sent_camp(1);
    capt_idler(CAPT_BASE + 4 * SENT_AWAY, 0);
    edict_t *unit = sent_one();
    T_ASSERT(G_BotGuardRemoved(unit));
    unit->health.value = 0;
    unit->svflags |= SVF_DEADMONSTER;
    level.time = 5000 - FRAMETIME;
    capt_frame();
    T_ASSERT(!G_BotGuardRemoved(unit));
    G_BotShutdown();
}

/* RemoveGuardPosition gives it to the map's script, which it then waits for. */
TEST(wc3_suicide_units, a_map_script_can_take_a_sent_unit) {
    sent_camp(1);
    capt_idler(CAPT_BASE + 4 * SENT_AWAY, 0);
    edict_t *unit = sent_one();
    capt_run(1000);
    G_BotRemoveGuardPosition(unit);
    float const x = unit->s.origin2.x;
    capt_run(3000);
    T_FEQ(unit->s.origin2.x, x, 1.0f);
    T_ASSERT(G_BotGuardRemoved(unit));
    G_BotShutdown();
}

TEST(wc3_suicide_units, a_bad_player_does_not_take_a_unit_out_of_the_wave) {
    botCaptain_t *captain = sent_camp(1);
    player_t *player = &game.clients[CAPT_BOT].ps;
    T_ASSERT(!G_BotSuicideUnits(player, 1, CAPT_FOOT, MAX_PLAYERS));
    T_EQ(G_BotCaptainSize(captain), 1u);
    G_BotShutdown();
}

/* The once-a-second search reads both the released unit and the player it was sent against. */
TEST(wc3_suicide_units, a_saved_order_needs_a_unit_and_a_valid_player) {
    cstring_t file = Test_TempPath("bot-sent-invalid.bin");
    sent_camp(1);
    edict_t *unit = sent_one();
    botHoming_t *order = level.bots[CAPT_BOT].removed_guards;
    order->unit = NULL;
    T_ASSERT(!WriteGame(file));
    order->unit = unit;
    order->victim = MAX_PLAYERS;
    T_ASSERT(!WriteGame(file));
    order->victim = -1;
    T_ASSERT(WriteGame(file));
    remove(file);
    G_BotShutdown();
}

TEST(wc3_suicide_units, a_loaded_game_keeps_them_going) {
    cstring_t file = Test_TempPath("bot-sent.bin");
    sent_camp(1);
    edict_t *foe = capt_idler(CAPT_BASE + 4 * SENT_AWAY, 0);
    uint32_t const at = (uint32_t)(sent_one() - g_edicts), target = (uint32_t)(foe - g_edicts);
    T_ASSERT(WriteGame(file));
    G_BotShutdown();
    T_ASSERT(ReadGame(file));
    remove(file);
    bot_t const *bot = level.bots + CAPT_BOT;
    T_EQ(ARRAY_COUNT(bot->removed_guards), 1u);
    T_EQ(bot->removed_guards[0].unit, g_edicts + at);
    T_EQ(bot->removed_guards[0].state, BOT_HOMING_SENT);
    T_EQ(bot->removed_guards[0].victim, CAPT_FOE);
    T_ASSERT(G_BotUnitAlive(g_edicts + target));
    G_BotShutdown();
}
#endif
