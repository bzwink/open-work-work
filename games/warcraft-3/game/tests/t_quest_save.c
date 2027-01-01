#ifdef BZ_TESTS

#include "t_utils.h"

/* NightElf05's main() gives its first quest three items; past the gate the script makes it again with two. */
TEST(wc3_save, a_loaded_quest_keeps_none_of_mains_items) {
    cstring_t const filename = Test_TempPath("wc3-save-quest-items.bin");

    setup_test_world();
    strlcpy(level.map_path, "Maps\\Campaign\\QuestItems.w3m", sizeof(level.map_path));
    FOR_LOOP(i, 2) {
        level.quests[i] = (quest_t){ .title = strdup("Saved quest"), .inuse = true, .enabled = true, .num_items = 2 };
        FOR_LOOP(j, 2) level.quests[i].items[j] = (questItem_t){ .description = strdup("Saved item"), .inuse = true };
    }
    T_ASSERT(WriteGame(filename));
    level.quests[0].items[2] = (questItem_t){ .description = strdup("Map startup item"), .inuse = true };
    level.quests[0].num_items = 3;
    T_ASSERT(ReadGame(filename));
    T_EQ(level.quests[0].num_items, 2);
    T_ASSERT(level.quests[0].items[1].inuse);
    T_ASSERT(!level.quests[0].items[2].inuse);
    T_ASSERT(G_LoadJassHandle("questitem", 2) == &level.quests[1].items[0]);
    remove(filename);
}

TEST(wc3_save, active_quest_count_may_differ_before_restore) {
    cstring_t const filename = Test_TempPath("wc3-save-quest-count.bin");

    reset_entities();
    setup_test_world();
    strlcpy(level.map_path, "Maps\\Campaign\\QuestCount.w3m", sizeof(level.map_path));
    level.quests[0] = (quest_t){ .title = strdup("Saved quest"), .inuse = true, .enabled = true };
    T_ASSERT(WriteGame(filename));

    level.quests[0].inuse = false;
    level.quests[1] = (quest_t){ .title = strdup("Map startup quest"), .inuse = true, .enabled = true };
    level.quests[2] = (quest_t){ .title = strdup("Another startup quest"), .inuse = true, .enabled = true };
    T_ASSERT(ReadGame(filename));
    T_ASSERT(level.quests[0].inuse);
    T_STREQ(level.quests[0].title, "Saved quest");
    T_ASSERT(!level.quests[1].inuse);
    T_ASSERT(!level.quests[2].inuse);
    remove(filename);
}

#endif
