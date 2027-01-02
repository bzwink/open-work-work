/*
 * cl_ime.h - IME composition state and text-input anchor rectangle (implemented in client/cl_input.c).
 */
#ifndef cl_ime_h
#define cl_ime_h

#include "common/shared.h"

cstring_t CL_ImeComposition(void);
bool CL_ImeComposing(void);
void CL_ImeClear(void);
void CL_SetTextInputRect(rect_t const *px);
void CL_SetTextInputSceneRect(rect_t const *scene_rect, float caret_x);
bool CL_GetTextInputRect(rect_t *out);

#endif /* cl_ime_h */
