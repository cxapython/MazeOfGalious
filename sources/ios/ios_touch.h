/*
  ios_touch.h - iOS touch virtual-button overlay for Maze of Galious.

  See ios_touch.cpp for the design notes.
*/
#ifndef MOG_IOS_TOUCH_H
#define MOG_IOS_TOUCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* Called at the very top of main(), before SDL_Init():
   sets SDL env vars (integer scaling, nearest quality, no mouse<->touch
   synthesis) and chdirs to the app bundle root where the game assets live. */
void mog_ios_early_init(void);

struct SDL_Surface;

/* Viewport metrics computed from UIKit (ios_shim.mm), so the touch overlay
   does not depend on the MOG_TOUCH_* env vars exported by the patched
   sdl12-compat. winW/winH are window points, vpX/vpY the integer-scale
   viewport origin in points, scalePts the surface->points scale factor.
   ok is 0 when UIKit metrics are unavailable (env-var fallback applies). */
typedef struct {
    double winW, winH;
    double vpX, vpY;
    double scalePts;
    int ok;
} MOGTouchMetrics;
void mog_ios_get_metrics(MOGTouchMetrics *m);

/* Installs the UIKit-level fallback touch observer (a gesture recognizer on
   SDL's view that reports touches without consuming them). Retries later if
   the SDL window is not up yet; harmless to call repeatedly. */
void mog_ios_uikit_touch_install(void);

/* Implemented in ios_touch.cpp, called from ios_shim.mm's recognizer.
   phase: 0=began, 1=moved, 2=ended, 3=cancelled. x/y are window-normalized
   (0..1) points; fingerId is a stable per-touch identity. */
void mog_ios_uikit_touch_cb(int phase, double x, double y, long long fingerId);

/* Registers the SDL2 finger-event watch (via dlopen'd SDL2) and prepares the
   overlay palette. Safe to call once SDL video is up. */
void mog_ios_touch_init(void);

/* Draws the virtual buttons onto the 640x400 game surface. Called after
   Render(screen) and before SDL_Flip(screen) so the overlay is scaled
   together with the game. */
void mog_ios_touch_draw(struct SDL_Surface *screen);

#ifdef __cplusplus
}
#endif

#endif /* MOG_IOS_TOUCH_H */
