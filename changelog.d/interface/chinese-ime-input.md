- **Chinese and CJK IME text input.** Enables native IME UI early in startup (`SDL_IME_SHOW_UI`), tracks
  `SDL_TEXTEDITING` composition inline with live `SDL_SetTextInputRect` caret positioning across chat, menus,
  dialogs, console, and editor, guards IME control keys, and keeps text editing and click carets UTF-8-aware.
