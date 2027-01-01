#ifdef BZ_TESTS
/* "Automatic abilities start switched on" (player/autocast_pref.c, cl_autocast_on): off, a user's units wait for the
 * right-click as in 1.29.2; on, each has its automatic ability on until the player switches it off, and a save keeps
 * that. See docs/games/warcraft-3/autocast.md#switched-on-from-the-start. */
#include "test.h"
#include "t_utils.h"
#include "../skills/s_skills.h"
#include "../player/autocast_pref.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
slkTestData_t *parse_slk_string(char const *text);
void free_slk_rows(slkTestData_t *rows);

#define ACP(a, b, c, d) MAKEFOURCC(a, b, c, d)

/* A Moon Well, a worker, a Goblin Sapper, a Sapper that can repair, and a unit without an automatic ability. */
static char const acp_units[] =
    "ID;PWXL;N;E\nC;X1;Y1;K\"unitAbilID\"\nC;X2;K\"auto\"\nC;X3;K\"abilList\"\n"
    "C;X1;Y2;K\"emow\"\nC;X2;K\"_\"\nC;X3;K\"Ambt\"\nC;X1;Y3;K\"hpea\"\nC;X2;K\"_\"\nC;X3;K\"Ahrp\"\n"
    "C;X1;Y4;K\"ngsp\"\nC;X2;K\"_\"\nC;X3;K\"Asds\"\nC;X1;Y5;K\"n0sr\"\nC;X2;K\"_\"\nC;X3;K\"Asds,Ahrp\"\n"
    "C;X1;Y6;K\"hfoo\"\nC;X2;K\"_\"\nC;X3;K\"_\"\nE\n";
static char const acp_abilities[] =
    "ID;PWXL;N;E\nC;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"levels\"\n"
    "C;X1;Y2;K\"Ambt\"\nC;X2;K\"Ambt\"\nC;X3;K1\nC;X1;Y3;K\"Ahrp\"\nC;X2;K\"Arep\"\nC;X3;K1\n"
    "C;X1;Y4;K\"Asds\"\nC;X2;K\"Asds\"\nC;X3;K1\nC;X1;Y5;K\"AHfa\"\nC;X2;K\"AHfa\"\nC;X3;K3\nE\n";

static struct { slkTestData_t *units, *abils, *old_units, *old_abils; } acp;

static void acp_choose(cstring_t on) { G_ClientCommand(g_edicts, 3, (cstring_t[]){ "userinfo", "cl_autocast_on", on }); }

static void acp_begin(void) {
    reset_entities();
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    g_edicts[0].client = game.clients;
    game.clients[0].ps.number = 0;
    acp.units = parse_slk_string(acp_units), acp.abils = parse_slk_string(acp_abilities);
    acp.old_units = G_SetSLKRows("UnitAbilities", acp.units), acp.old_abils = G_SetSLKRows("AbilityData", acp.abils);
}

static void acp_end(void) {
    acp_choose("0");
    G_SetSLKRows("AbilityData", acp.old_abils), G_SetSLKRows("UnitAbilities", acp.old_units);
    free_slk_rows(acp.abils), free_slk_rows(acp.units);
    reset_entities();
    setup_test_world();
}

static edict_t *acp_unit(uint32_t type, uint32_t player) {
    static UnitBalance_t const balance = { 0 };
    edict_t *unit = alloc_test_unit(type, 0, 0);
    unit->s.player = player;
    unit->svflags |= SVF_MONSTER;
    unit->health.value = unit->health.max_value = 100;
    if (!unit->data.UnitBalance) unit->data.UnitBalance = &balance;
    return unit;
}

static uint32_t acp_on(edict_t *unit) {
    level.framenum = 0; /* a frame that looks at the units */
    G_SwitchAutocastsOn();
    return unit->unit_state && unit->aiflags & AI_AUTOCAST_ACTIVE ? unit->unit_state->autocast : 0;
}

TEST(wc3_autocast_pref, units_start_switched_on_for_a_player_who_chose_it) {
    acp_begin();
    edict_t *well = acp_unit(ACP('e','m','o','w'), 0), *worker = acp_unit(ACP('h','p','e','a'), 0);
    edict_t *other = acp_unit(ACP('h','p','e','a'), 1), *plain = acp_unit(ACP('h','f','o','o'), 0);
    T_EQ(acp_on(well), 0u);
    acp_choose("1");
    T_EQ(acp_on(well), ACP('A','m','b','t'));
    T_EQ(acp_on(worker), ACP('A','h','r','p'));
    T_ASSERT(worker->aiflags & AI_AUTOCAST_REPAIR);
    T_EQ(acp_on(other), 0u);
    T_EQ(acp_on(plain), 0u);
    acp_end();
}

TEST(wc3_autocast_pref, one_switched_off_stays_off) {
    acp_begin();
    acp_choose("1");
    edict_t *worker = acp_unit(ACP('h','p','e','a'), 0);
    T_EQ(acp_on(worker), ACP('A','h','r','p'));
    T_ASSERT(S_AutocastOrder(worker, ACP('A','h','r','p'), false));
    T_EQ(acp_on(worker), 0u);
    T_ASSERT(worker->aiflags & AI_AUTOCAST_LEFT_OFF);
    T_ASSERT(S_AutocastOrder(worker, ACP('A','h','r','p'), true));
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_LEFT_OFF));
    /* The same by the card's right-click. */
    G_SelectEntity(game.clients, worker);
    G_ClientCommand(g_edicts, 2, (cstring_t[]){ "autocast", "Ahrp" });
    T_EQ(acp_on(worker), 0u);
    G_DeselectEntity(game.clients, worker);
    acp_end();
}

TEST(wc3_autocast_pref, a_hero_learns_one_and_a_sapper_keeps_itself) {
    acp_begin();
    acp_choose("1");
    edict_t *hero = acp_unit(ACP('h','f','o','o'), 0);
    T_EQ(acp_on(hero), 0u);
    G_InitUnitState(hero);
    hero->unit_state->ranks[0] = MAKE(heroability_t, .code = ACP('A','H','f','a'), .level = 1);
    T_EQ(acp_on(hero), ACP('A','H','f','a'));
    T_EQ(acp_on(acp_unit(ACP('n','g','s','p'), 0)), 0u);
    T_EQ(acp_on(acp_unit(ACP('n','0','s','r'), 0)), ACP('A','h','r','p'));
    acp_end();
}
#endif
