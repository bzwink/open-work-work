/*
 * ed_main.c - the editor module's entry point (GetEditorAPI, client/editor.h) and its frame: window events become
 * Nuklear input, then the map, its overlays and the editor's own window parts are drawn, Nuklear last.
 */
#include "ed_local.h"
#include "ed_control.h"
#include "ed_escape.h"
#include "ed_height.h"
#include "ed_keypan.h"
#include "ed_recent.h"
#include "ed_dropfile.h"
#include "ed_minimap.h"
#include "ed_scale.h"
#include "ed_font.h"
#include "ed_newmap.h"
#include "ed_workspace.h"
#include "ed_console.h"
#include "ed_agent.h"
#include "ed_agent_input.h"
#include "ed_assets.h"
#include "ed_playlog.h"
#include <stdarg.h>

#define ED_EDIT_PAD 1.0f // pixels; a field's padding above and below its text: WorldEditLayout.txt's 18-pixel fields hold
                         // the 13-pixel font with it and Nuklear's border, not with Nuklear's own 4

edState_t ed;

/* SDL keys Nuklear's fields and lists know; with Ctrl, the editing keys of the second table come first. */
typedef struct {
    SDL_Keycode sym;
    enum nk_keys key;
} edKey_t;

static edKey_t const ed_keys[] = {
    { SDLK_LSHIFT, NK_KEY_SHIFT },
    { SDLK_RSHIFT, NK_KEY_SHIFT },
    { SDLK_LCTRL, NK_KEY_CTRL },
    { SDLK_RCTRL, NK_KEY_CTRL },
    { SDLK_DELETE, NK_KEY_DEL },
    { SDLK_RETURN, NK_KEY_ENTER },
    { SDLK_KP_ENTER, NK_KEY_ENTER },
    { SDLK_TAB, NK_KEY_TAB },
    { SDLK_BACKSPACE, NK_KEY_BACKSPACE },
    { SDLK_LEFT, NK_KEY_LEFT },
    { SDLK_RIGHT, NK_KEY_RIGHT },
    { SDLK_UP, NK_KEY_UP },
    { SDLK_DOWN, NK_KEY_DOWN },
    { SDLK_HOME, NK_KEY_TEXT_START },
    { SDLK_END, NK_KEY_TEXT_END },
    { SDLK_PAGEUP, NK_KEY_SCROLL_UP },
    { SDLK_PAGEDOWN, NK_KEY_SCROLL_DOWN },
};

static edKey_t const ed_ctrl_keys[] = {
    { SDLK_a, NK_KEY_TEXT_SELECT_ALL },
    { SDLK_c, NK_KEY_COPY },
    { SDLK_v, NK_KEY_PASTE },
    { SDLK_x, NK_KEY_CUT },
    { SDLK_LEFT, NK_KEY_TEXT_WORD_LEFT },
    { SDLK_RIGHT, NK_KEY_TEXT_WORD_RIGHT },
};

static struct {
    uint8_t sdl;
    enum nk_buttons nk;
} const ed_buttons[] = {
    { SDL_BUTTON_LEFT, NK_BUTTON_LEFT },
    { SDL_BUTTON_MIDDLE, NK_BUTTON_MIDDLE },
    { SDL_BUTTON_RIGHT, NK_BUTTON_RIGHT },
};

/* The status bar shows World Editor's own error and the path; the console drawer, toast and log keep the detail. */
void Ed_Fail(edString_t error, cstring_t path, cstring_t fmt, ...) {
    char detail[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt, args);
    va_end(args);
    snprintf(ed.status, sizeof(ed.status), *path ? "%s (%s)" : "%s", Ed_Text(error), path);
    Ed_ConsoleLog(EDP_TOAST_ERROR, ed.status);
    Edp_Toast(EDP_TOAST_ERROR, ed.status);
    fprintf(stderr, "editor: %s: %s\n", ed.status, detail);
}

static bool Ed_FindKey(edKey_t const *table, size_t count, SDL_Keycode sym, enum nk_keys *key) {
    FOR_LOOP(i, count) if (table[i].sym == sym) return *key = table[i].key, true;
    return false;
}

static char ed_ime_comp[128]; /* active SDL_TEXTEDITING pre-edit UTF-8 string while a Nuklear field is focused */
static SDL_Rect ed_ime_rect;
static bool ed_ime_rect_valid;

static bool Ed_ImeKey(SDL_Keycode sym) {
    return sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_ESCAPE ||
           sym == SDLK_BACKSPACE || sym == SDLK_DELETE || sym == SDLK_TAB ||
           sym == SDLK_PAGEUP || sym == SDLK_PAGEDOWN ||
           sym == SDLK_LEFT || sym == SDLK_RIGHT || sym == SDLK_UP || sym == SDLK_DOWN ||
           sym == SDLK_HOME || sym == SDLK_END;
}

static void Ed_ImeFrame(void) {
    struct nk_window *target = NULL;
    for (struct nk_window *w = ed.nk->begin; w; w = w->next) {
        if (!(w->flags & NK_WINDOW_HIDDEN) && w->edit.active) target = w;
    }
    if (!target) {
        ed_ime_comp[0] = '\0';
        return;
    }
    float const scale = ed.scale > 0.0f ? ed.scale : 1.0f;
    SDL_Rect const r = {
        (int)MAX(0.0f, target->bounds.x * scale), (int)MAX(0.0f, target->bounds.y * scale),
        (int)MAX(16.0f, target->bounds.w * scale), (int)MAX(24.0f, MIN(target->bounds.h, 32.0f) * scale),
    };
    if (!ed_ime_rect_valid || ed_ime_rect.x != r.x || ed_ime_rect.y != r.y ||
        ed_ime_rect.w != r.w || ed_ime_rect.h != r.h) {
        ed_ime_rect = r;
        ed_ime_rect_valid = true;
        SDL_SetTextInputRect((SDL_Rect *)&r);
    }
    if (!ed_ime_comp[0] || !ed.nk->style.font) return;
    char chip[136];
    snprintf(chip, sizeof(chip), "[%s]", ed_ime_comp);
    struct nk_user_font const *font = ed.nk->style.font;
    int const len = (int)strlen(chip);
    float const w = font->width(font->userdata, font->height, chip, len) + 12.0f;
    float const h = font->height + 8.0f;
    float const x = MIN(MAX(4.0f, target->bounds.x + 8.0f), MAX(4.0f, (float)ed.window.width - w - 4.0f));
    float const y = MIN(MAX(4.0f, target->bounds.y + target->bounds.h - h - 4.0f), MAX(4.0f, (float)ed.window.height - h - 4.0f));
    struct nk_rect const box = nk_rect(x, y, w, h);
    if (nk_begin(ed.nk, "IMEComposition", box, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ed.nk);
        nk_window_set_bounds(ed.nk, "IMEComposition", box);
        nk_fill_rect(cv, box, 3.0f, nk_rgba(24, 24, 30, 235));
        nk_stroke_rect(cv, box, 3.0f, 1.0f, nk_rgba(210, 175, 95, 220));
        nk_draw_text(cv, nk_rect(box.x + 6.0f, box.y + 4.0f, w - 12.0f, font->height),
                     chip, len, font, nk_rgba(0, 0, 0, 0), nk_rgb(255, 255, 255));
    }
    nk_end(ed.nk);
    /* Restore focus to the edited window: Nuklear focuses a newly begun window even with NK_WINDOW_NO_INPUT. */
    nk_window_set_focus(ed.nk, target->name_string);
}

/* One SDL event as Nuklear input, as the backend's nk_sdl_handle_event does; the modifiers come with the event. */
static void Ed_NuklearInput(SDL_Event const *e) {
    enum nk_keys key;
    switch (e->type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        if (ed_ime_comp[0] && Ed_ImeKey(e->key.keysym.sym)) break;
        if (((e->key.keysym.mod & KMOD_CTRL) &&
             Ed_FindKey(ed_ctrl_keys, sizeof(ed_ctrl_keys) / sizeof(*ed_ctrl_keys), e->key.keysym.sym, &key)) ||
            Ed_FindKey(ed_keys, sizeof(ed_keys) / sizeof(*ed_keys), e->key.keysym.sym, &key))
            nk_input_key(ed.nk, key, e->type == SDL_KEYDOWN);
        break;
    case SDL_TEXTEDITING:
        strlcpy(ed_ime_comp, e->edit.text, sizeof(ed_ime_comp));
        break;
    case SDL_TEXTINPUT: {
        ed_ime_comp[0] = '\0';
        int const had = ed.nk->input.keyboard.text_len, n = (int)strlen(e->text.text);
        for (cstring_t p = e->text.text; *p;) {
            nk_rune rune;
            int const len = nk_utf_decode(p, &rune, (int)strlen(p));
            if (!len) break;
            nk_input_unicode(ed.nk, rune), p += len;
        }
        if (ed.nk->input.keyboard.text_len - had < n)
            fprintf(stderr, "editor: typed text past %d bytes in one frame is lost\n", NK_INPUT_MAX - 1);
        break;
    }
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        FOR_LOOP(i, sizeof(ed_buttons) / sizeof(*ed_buttons)) {
            if (ed_buttons[i].sdl != e->button.button) continue;
            bool const down = e->type == SDL_MOUSEBUTTONDOWN;
            if (ed_buttons[i].nk == NK_BUTTON_LEFT && e->button.clicks > 1)
                nk_input_button(ed.nk, NK_BUTTON_DOUBLE, e->button.x, e->button.y, down);
            nk_input_button(ed.nk, ed_buttons[i].nk, e->button.x, e->button.y, down);
        }
        break;
    case SDL_MOUSEMOTION:
        nk_input_motion(ed.nk, e->motion.x, e->motion.y);
        break;
    case SDL_MOUSEWHEEL:
        nk_input_scroll(ed.nk, nk_vec2((float)e->wheel.x, (float)e->wheel.y));
        break;
    }
}

/* Before a frame's input, while no dialog is up (the toasts are drawn then): the focus a toast took back to the
 * window under it (Edp_ToastSettle). A dialog has the keys itself. */
static void Ed_ToastSettle(void) {
    if (ed.dialog == DLG_NONE) Edp_ToastSettle(ed.nk);
}

/* The pointer is over a menu, dialog or bar of the last frame, not over the map; the overlay canvas, a background
 * window, does not count. */
static bool Ed_OverUI(void) {
    struct nk_input const *in = &ed.nk->input;
    if (Edp_PaletteIsOpen() || Ed_WorkspaceDock()->drag_split) return true;
    for (struct nk_window const *w = ed.nk->begin; w; w = w->next) {
        if (w->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_BACKGROUND)) continue;
        if (nk_input_is_mouse_hovering_rect(in, w->bounds)) return true;
        if (w->popup.active && w->popup.win && nk_input_is_mouse_hovering_rect(in, w->popup.win->bounds)) return true;
    }
    return false;
}

static void Ed_Event(SDL_Event const *in) {
    SDL_Event const scaled = Ed_Scaled(in), *e = &scaled;
    if (!ed.input) nk_input_begin(ed.nk), Ed_ToastSettle(), ed.input = true;
    Ed_NuklearInput(e);
    Ed_KeyPanEvent(e);
    if (e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) ed_ime_comp[0] = '\0';
    if (e->type == SDL_QUIT) {
        Ed_Ask(AFTER_QUIT);
        return;
    }
    if (ed_ime_comp[0] && (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) && Ed_ImeKey(e->key.keysym.sym)) return;
    if (Ed_DropEvent(e)) return; /* a dropped map opens, other files are imported (ed_dropfile.c) */
    if (Ed_WorkspaceEvent(e)) return;
    if (e->type == SDL_KEYDOWN && e->key.keysym.sym == SDLK_ESCAPE && Ed_EscapeKey()) return;
    if (ed.dialog != DLG_NONE) return;
    if (e->type == SDL_KEYDOWN && !Ed_HeightShortcut(e)) Ed_Shortcut(e);
    else if (ed.drag != DRAG_NONE || !(Ed_OverUI() || Ed_DropDownTakes(e))) Ed_ViewEvent(e);
    else if (e->type == SDL_MOUSEMOTION) ed.over_map = false; /* no brush drawn under a window part */
}

/* An event, with whose it is (the user's or a script's) known while it is handled (ed_agent_input.c) */
static void Ed_EventFrom(SDL_Event const *in) { Ed_AgentInput(in, true), Ed_Event(in), Ed_AgentInput(in, false); }

static bool Ed_Frame(uint32_t msec) {
    Ed_AgentFrame(true); /* what the frame does on a gesture is the gesture's source's (ed_agent_input.c) */
    ed.time += msec;
    if (!ed.input) nk_input_begin(ed.nk), Ed_ToastSettle();
    nk_input_end(ed.nk);
    ed.input = false;
    size2_t const px = ed.re->GetWindowSize();
    ed.window = (size2_t){ (uint32_t)(px.width / ed.scale), (uint32_t)(px.height / ed.scale) };
    Ed_FontFrame(); /* baked again when the window moved to a screen of another density */
    Ed_WorkspaceBeginFrame(msec);
    Ed_KeyPanFrame(msec);
    Ed_ViewFrame(msec);
    Ed_PlayLogPump(); /* every frame, the Play tab shown or not: the test game's pipe must not fill */
    Ed_UIFrame();
    Ed_ImeFrame();
    EdGL_Render();
    Ed_AgentFrame(false);
    return !ed.quit;
}

/* Nuklear's clipboard through SDL's, as its SDL backend wires it, but the module's own, so the test build's device
 * has it too: Ctrl+V in a field pastes the system's text (ed_paste puts a file's there), each CR LF as the LF the
 * fields keep (Windows' clipboard has CR LF). A paste the field cannot take, full or read-only, is logged: Nuklear
 * drops it without a word. */
static void Ed_ClipPaste(nk_handle user, struct nk_text_edit *edit) {
    char *text = SDL_GetClipboardText(), *out = text;
    for (char const *p = text ? text : ""; *p; p++)
        if (p[0] != '\r' || p[1] != '\n') *out++ = *p;
    if (out) *out = '\0';
    int const len = text ? (int)(out - text) : 0, glyphs = len ? nk_utf_len(text, len) : 0;
    int const sel = edit->select_end - edit->select_start, had = edit->string.len - (sel < 0 ? -sel : sel);
    /* HACK: nk_textedit_paste (4.13.4) hands its length to nk_str_insert_text_utf8, which counts glyphs, and moves the
     * caret by it: given the bytes, as its SDL backend gives them, text with a character of more than one byte came in
     * with bytes from past its end, the caret past it. Given the glyphs both are right, and only its own undo record,
     * which the editor binds to no key, comes out short. The fix belongs upstream; vendor/nuklear stays verbatim. */
    if (glyphs) nk_textedit_paste(edit, text, glyphs);
    if (len && edit->string.len != had + glyphs) {
        edit->cursor = MIN(edit->cursor, edit->string.len);
        fprintf(stderr, "editor: %d bytes from the clipboard not pasted: the field is full or read-only\n", len);
    }
    SDL_free(text);
    (void)user;
}

static void Ed_ClipCopy(nk_handle user, char const *text, int len) {
    char *copy = len > 0 ? malloc((size_t)len + 1) : NULL;
    if (copy) memcpy(copy, text, (size_t)len), copy[len] = '\0';
    if (copy && SDL_SetClipboardText(copy)) fprintf(stderr, "editor: the clipboard took nothing: %s\n", SDL_GetError());
    free(copy);
    (void)user;
}

static bool Ed_Init(cstring_t map) {
    ed.scale = Ed_Scale();
    ed.nk = EdGL_Init();
    Ed_FontInit();
    ed.nk->clip = (struct nk_clipboard){ .paste = Ed_ClipPaste, .copy = Ed_ClipCopy };
    Ed_WorkspaceInit();
    Ed_AgentInit(); /* its bottom-dock tab beside the Console */
    ed.nk->style.edit.padding.y = ED_EDIT_PAD;
    ed.layers[LAYER_DOODADS] = ed.layers[LAYER_UNITS] = ed.layers[LAYER_REGIONS] = ed.layers[LAYER_CAMERAS] = true;
    ed.sel.index = -1, ed.brush.tool = -1;
    Ed_LoadPathing(); /* first: the Doodad palette's tables are read through its reader as the strings load */
    Ed_LoadWorldEdit();
    Ed_UIInit();
    Ed_ControlInit();
    Ed_RecentLoad();
    Ed_AssetsInit();
    if (map) Ed_Open(map);
    else Ed_NewMapStart();
    return true;
}

static void Ed_Shutdown(void) {
    Ed_ControlShutdown();
    Ed_AgentShutdown();
    Ed_WorkspaceShutdown();
    Ed_Close();
    Ed_AssetsShutdown();
    Ed_FreeWorldEdit();
    Ed_FreeMinimap();
    Ed_FreePathing();
    free(ed.maps);
    EdGL_Shutdown();
    ed_ime_comp[0] = '\0';
    ed_ime_rect_valid = false;
    editorImport_t const ei = ed.ei;
    memset(&ed, 0, sizeof(ed));
    ed.ei = ei, ed.re = ei.re;
}

editorExport_t GetEditorAPI(editorImport_t const *import) {
    ed.ei = *import, ed.re = import->re;
    return (editorExport_t){
        .version = EDITOR_API_VERSION,
        .Init = Ed_Init,
        .Shutdown = Ed_Shutdown,
        .Event = Ed_EventFrom,
        .Frame = Ed_Frame,
        .BridgeBegin = Ed_AgentBegin,
        .BridgeEnd = Ed_AgentEnd,
        .BridgeHold = Ed_AgentHold,
    };
}
