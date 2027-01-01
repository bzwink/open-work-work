#ifndef cl_pointer_h
#define cl_pointer_h

#include "common/shared.h"
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

/* The gameplay pointer: where it is, what it is over, and the structure held under it (client/cl_input.c, and
 * client/cl_view.c for the world under it). Included by client.h. */
typedef struct {
    vec2_t world; /* where the pointer last was over the world, on the screen */
    bool waits;   /* a structure taken from the HUD still waits there */
} worldPointer_t;

vec2_t CL_MouseScroll(void);
bool CL_GameplayInputReady(void);
bool CL_MouseOverGameplayUI(void);
bool CL_PlacementPoint(float x, float y, vec3_t *point);
bool CL_PlacementPointer(vec2_t *at);
bool CL_MouseCaptured(void);
#if defined(__IPHONEOS__) || (defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
void CL_DrawTouchFeedback(void);
#else
static inline void CL_DrawTouchFeedback(void) {}
#endif
/* Touch overlay (UIKit, packaging/ipad/launcher): group/home actions and
 * the state it polls to draw itself. */
void CL_TouchGroupTap(int group);
void CL_TouchGroupAssign(int group);
void CL_TouchHomeTap(void);
void CL_TouchTabTap(void);
int CL_TouchGroupCount(int group);
bool CL_TouchOverlayVisible(void);

#endif
