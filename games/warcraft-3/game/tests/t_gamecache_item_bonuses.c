/*
 * t_gamecache_item_bonuses.c — a Hero carried through three maps keeps the attributes, life and mana its items give
 * once. StoreUnit kept them in the Hero's own numbers and RestoreUnit's items added them again on every map.
 */
#ifdef BZ_TESTS

#include "t_utils.h"

/* A ring of +1 strength, +4 agility and +5 intelligence, and a horn of +200 life and +100 mana. */
static char const gcib_items[] =
    "ID;PWXL;N;EBB;Y3;X4\n"
    "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"abilList\"\nC;Y1;X4;K\"HP\"\n"
    "C;Y2;X1;K\"ratf\"\nC;Y2;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y2;X3;K\"AIab\"\nC;Y2;X4;K75\n"
    "C;Y3;X1;K\"spro\"\nC;Y3;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y3;X3;K\"AIml,AImm\"\nC;Y3;X4;K75\nE\n";
static char const gcib_abilities[] =
    "ID;PWXL;N;EBB;Y5;X5\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\nC;Y1;X4;K\"DataB1\"\nC;Y1;X5;K\"DataC1\"\n"
    "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K6\nC;Y2;X4;K0\nC;Y2;X5;K1\n"
    "C;Y3;X1;K\"AIab\"\nC;Y3;X2;K\"AIab\"\nC;Y3;X3;K4\nC;Y3;X4;K5\nC;Y3;X5;K1\n"
    "C;Y4;X1;K\"AIml\"\nC;Y4;X2;K\"AIml\"\nC;Y4;X3;K200\nC;Y5;X1;K\"AImm\"\nC;Y5;X2;K\"AImm\"\nC;Y5;X3;K100\nE\n";

static cstring_t const gcib_jass =
    "function Same takes unit a, unit b, string what returns nothing\n"
    " call BJassAssert(GetHeroStr(a, true) == GetHeroStr(b, true), what + \" strength \" + I2S(GetHeroStr(b, true)))\n"
    " call BJassAssert(GetHeroAgi(a, true) == GetHeroAgi(b, true), what + \" agility \" + I2S(GetHeroAgi(b, true)))\n"
    " call BJassAssert(GetHeroInt(a, true) == GetHeroInt(b, true), what + \" intelligence \" + I2S(GetHeroInt(b, true)))\n"
    " call BJassAssert(GetHeroAgi(a, false) == GetHeroAgi(b, false), what + \" own agility \" + I2S(GetHeroAgi(b, false)))\n"
    " call BJassAssert(RAbsBJ(GetUnitState(a, UNIT_STATE_MAX_LIFE) - GetUnitState(b, UNIT_STATE_MAX_LIFE)) < 0.1, what + \" maximum life \" + R2S(GetUnitState(b, UNIT_STATE_MAX_LIFE)))\n"
    " call BJassAssert(RAbsBJ(GetUnitState(a, UNIT_STATE_LIFE) - GetUnitState(b, UNIT_STATE_LIFE)) < 0.1, what + \" life \" + R2S(GetUnitState(b, UNIT_STATE_LIFE)))\n"
    " call BJassAssert(RAbsBJ(GetUnitState(a, UNIT_STATE_MAX_MANA) - GetUnitState(b, UNIT_STATE_MAX_MANA)) < 0.1, what + \" maximum mana \" + R2S(GetUnitState(b, UNIT_STATE_MAX_MANA)))\n"
    "endfunction\n"
    "function Carry takes integer first, integer second, boolean scripted returns nothing\n"
    " local gamecache c = InitGameCache(\"oww-test-item-bonus-memory-only.w3v\")\n"
    " local unit a = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
    " local integer agi = GetHeroAgi(a, true)\n"
    " local unit b\n"
    " if scripted then\n"
    "  call BlzSetUnitMaxHP(a, 1234)\n"
    "  call BlzSetUnitMaxMana(a, 777)\n"
    " endif\n"
    " call UnitAddItemById(a, first)\n"
    " if second != 0 then\n"
    "  call UnitAddItemById(a, second)\n"
    " endif\n"
    " call BJassAssert(first != 'ratf' or GetHeroAgi(a, true) == agi + 4, \"the ring gives nothing\")\n"
    " call SetUnitState(a, UNIT_STATE_LIFE, GetUnitState(a, UNIT_STATE_MAX_LIFE) * 0.5)\n"
    " call StoreUnit(c, \"NightElf02\", \"Tyrande\", a)\n"
    " set b = RestoreUnit(c, \"NightElf02\", \"Tyrande\", Player(0), 128.0, 0.0, 0.0)\n"
    " call Same(a, b, \"one map on:\")\n"
    " call StoreUnit(c, \"NightElf03\", \"Tyrande\", b)\n"
    " set b = RestoreUnit(c, \"NightElf03\", \"Tyrande\", Player(0), 256.0, 0.0, 0.0)\n"
    " call Same(a, b, \"two maps on:\")\n"
    "endfunction\n"
    "function main takes nothing returns nothing\n"
    " call Carry('ratf', 0, false)\n"
    " call Carry('spro', 0, false)\n"
    " call Carry('ratf', 'spro', false)\n"
    " call Carry('spro', 'ratf', false)\n"
    " call Carry('spro', 'spro', true)\n"
    " call Carry('spro', 'ratf', true)\n"
    " call Carry('ratf', 'spro', true)\n"
    "endfunction\n";

TEST(wc3_gamecache_item_bonuses, a_carried_hero_gets_its_items_bonuses_once) {
    slkTestData_t *items = parse_slk_string(gcib_items), *abils = parse_slk_string(gcib_abilities);
    slkTestData_t *old_items = G_SetSLKRows("ItemData", items), *old_abils = G_SetSLKRows("AbilityData", abils);

    setup_test_world();
    T_ASSERT(run_test_jass(gcib_jass));
    G_SetSLKRows("ItemData", old_items), G_SetSLKRows("AbilityData", old_abils);
    free_slk_rows(items), free_slk_rows(abils);
}

#endif
