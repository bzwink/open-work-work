/*
 * test_editor_ime.c - SDL_TEXTEDITING pre-edit overlay, key guards, and commit clearing in map editor dialogs.
 */
#include <string.h>

#include "test_editor.h"
#include "games/warcraft-3/editor/ed_props.h"

static void te_ime_key_tap(SDL_Keycode sym) {
    TE_Key(sym, 0);
    SDL_PushEvent(&(SDL_Event){ .key = { .type = SDL_KEYUP, .state = SDL_RELEASED, .keysym = { .sym = sym } } });
}

static void te_ime_editing(cstring_t text) {
    SDL_Event e = { .edit = { .type = SDL_TEXTEDITING } };
    strlcpy(e.edit.text, text ? text : "", sizeof(e.edit.text));
    te.ex.Event(&e);
    te.wait = 1;
}

static void te_ime_step(void) {
    switch (te.stage) {
    case 0:
        if (ed.doc.open) Ed_CmdMapDescription(), te.wait = 2, te.stage++;
        break;
    case 1:
        if (TE_Find("Pathing fixture")) te_ime_key_tap(SDLK_TAB), te.stage++;
        break;
    case 2:
        te_ime_editing("zhong'lu");
        te.stage++;
        break;
    case 3:
        T_ASSERT(TE_Find("[zhong'lu]"));
        te_ime_key_tap(SDLK_ESCAPE);
        te_ime_key_tap(SDLK_TAB);
        te_ime_key_tap(SDLK_RETURN);
        te_ime_key_tap(SDLK_BACKSPACE);
        te.wait = 2, te.stage++;
        break;
    case 4:
        T_EQ(ed.dialog, DLG_MAPPROPS);
        T_ASSERT(TE_Find("[zhong'lu]"));
        TE_Type("\xe4\xb8\xad\xe8\xb7\xaf");
        te.wait = 1, te.stage++;
        break;
    case 5:
        T_ASSERT(TE_Find("\xe4\xb8\xad\xe8\xb7\xaf"));
        T_ASSERT(!TE_Find("[zhong'lu]"));
        te_ime_key_tap(SDLK_ESCAPE);
        te.wait = 2, te.stage++;
        break;
    case 6:
        if (ed.dialog == DLG_NONE) TE_Close(), te.stage++;
        break;
    }
}

TEST(editor_ime, composition_guards_dialog_keys_and_clears_on_commit) {
    TE_Begin(te_ime_step);
    Cvar_Set("fs_expansion", "0");
    TE_Run(TE_PATHING);
    T_EQ(te.stage, 7u);
}
