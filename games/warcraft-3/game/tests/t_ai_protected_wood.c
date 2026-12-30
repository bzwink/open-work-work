/* Night Elf 3 makes every tree round the Undead base invulnerable and orders three Ghouls to the trees that hide Furion,
 * with a Graveyard beside them. The first HarvestWood pass called them home to the protected trees, where they chopped
 * for the rest of the mission without felling one, so "Trees Remaining" stayed at 99 and the Undead could not win. */
#ifdef BZ_TESTS
#include "test.h"
#include "t_utils.h"

void unit_stand(edict_t *self);
void SP_monster_tree(edict_t *self);

#define APW_PLAYER 2 // Computer slot
#define APW_CREW 3 // the mission's Ghouls

static edict_t *apw_crew[APW_CREW], *apw_home, *apw_far[APW_CREW];

static edict_t *apw_tree(float x, float y) {
    edict_t *tree = alloc_test_unit(MAKEFOURCC('L','T','l','t'), x, y);
    SP_monster_tree(tree);
    G_AddDestructable(tree);
    G_GetDestructable(tree)->item_table = (uint32_t)-1;
    tree->targtype = TARG_TREE; tree->health.value = tree->health.max_value = 100;
    return tree;
}

static edict_t *apw_drop(uint32_t type, float x, float y) {
    static UnitAbilities_t const deposit = { .abilList = "Arlm" };
    edict_t *drop = alloc_test_unit(type, x, y);
    drop->s.player = APW_PLAYER; drop->svflags |= SVF_MONSTER; drop->stand = unit_stand;
    drop->data.UnitAbilities = &deposit;
    return drop;
}

/* A hall with one tree beside it, a Graveyard 3000 east with three, and the crew between them. */
static void apw_begin(bool protect_home) {
    static UnitAbilities_t const gather = { .abilList = "Ahar" };
    reset_entities();
    setup_test_world();
    level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[APW_PLAYER].playerType = kPlayerTypeComputer;
    game.clients[APW_PLAYER].jass.controller = 1;
    game.clients[APW_PLAYER].ps.number = APW_PLAYER;
    apw_drop(MAKEFOURCC('u','n','p','l'), 0, 0)->script_unit_types |= 1u << WC3_UNIT_TYPE_TOWNHALL;
    apw_drop(MAKEFOURCC('u','g','r','v'), 3000, 0);
    apw_home = apw_tree(-704, 448);
    G_SetUnitFlag(apw_home, UNIT_FLAG_INVULNERABLE, protect_home);
    FOR_LOOP(i, APW_CREW) {
        apw_far[i] = apw_tree(3400 + 128 * (float)i, 0);
        apw_crew[i] = unit_create(APW_PLAYER, MAKEFOURCC('h','p','e','a'), &MAKE(vec2_t, 1000 + 100 * (float)i, 300), 270);
        apw_crew[i]->data.UnitAbilities = &gather;
        apw_crew[i]->script_unit_types |= 1u << WC3_UNIT_TYPE_PEON;
    }
}

static void apw_pass(void) {
    G_BotClearHarvest(&game.clients[APW_PLAYER].ps);
    G_BotHarvest(&game.clients[APW_PLAYER].ps, 0, APW_CREW, false);
}

static void apw_end(void) {
    G_BotStop(APW_PLAYER);
    game.clients[APW_PLAYER].jass.controller = 0;
    reset_entities();
}

TEST(wc3_ai_protected_wood, a_woodcutter_the_map_sent_stays_at_its_tree) {
    apw_begin(true);
    FOR_LOOP(i, APW_CREW) T_ASSERT(unit_issuetargetorder(apw_crew[i], "harvest", apw_far[i]));
    apw_pass();
    FOR_LOOP(i, APW_CREW) T_EQ(apw_crew[i]->orders->resource_goal, apw_far[i]);
    apw_pass();
    FOR_LOOP(i, APW_CREW) T_EQ(apw_crew[i]->orders->resource_goal, apw_far[i]);
    apw_end();
}

/* Two to a tree, nearest the Graveyard first; the third takes the tree behind it. */
TEST(wc3_ai_protected_wood, an_idle_one_goes_to_the_open_tree_nearest_a_drop_off) {
    uint32_t at[2] = { 0 };
    apw_begin(true);
    apw_pass();
    FOR_LOOP(i, APW_CREW) FOR_LOOP(k, 2) at[k] += apw_crew[i]->orders->resource_goal == apw_far[k];
    T_EQ(at[0], 2u);
    T_EQ(at[1], 1u);
    apw_end();
}

/* As in a save made before, or where the next tree a worker took itself is a protected one. */
TEST(wc3_ai_protected_wood, one_that_chops_at_a_protected_tree_is_sent_on) {
    apw_begin(false);
    apw_pass();
    FOR_LOOP(i, APW_CREW) apw_crew[i]->orders->resource_goal = apw_home;
    G_SetUnitFlag(apw_home, UNIT_FLAG_INVULNERABLE, true);
    apw_pass();
    FOR_LOOP(i, APW_CREW) T_ASSERT(apw_crew[i]->orders->resource_goal != apw_home);
    apw_end();
}

TEST(wc3_ai_protected_wood, a_tree_that_falls_is_still_taken_at_home) {
    apw_begin(false);
    T_ASSERT(unit_issuetargetorder(apw_crew[0], "harvest", apw_far[0]));
    apw_pass();
    T_EQ(apw_crew[0]->orders->resource_goal, apw_home);
    apw_end();
}
#endif
