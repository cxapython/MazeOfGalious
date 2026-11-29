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

struct SDL_Surface *mog_ios_video_mode(int game_width, int game_height, int depth, unsigned int flags);
int mog_ios_horizontal_safe_inset(void);

/* Installs the UIKit-level fallback touch observer (a gesture recognizer on
   SDL's view that reports touches without consuming them). Retries later if
   the SDL window is not up yet; harmless to call repeatedly. */
void mog_ios_uikit_touch_install(void);

/* Implemented in ios_touch.cpp, called from ios_shim.mm's recognizer.
   phase: 0=began, 1=moved, 2=ended, 3=cancelled. x/y are window points;
   fingerId is a stable per-touch identity. */
void mog_ios_uikit_touch_cb(int phase, int x, int y, long long fingerId);

/* Registers the SDL2 finger-event watch (via dlopen'd SDL2) and prepares the
   overlay palette. Safe to call once SDL video is up. */
void mog_ios_touch_init(void);

/* Draws the virtual buttons onto the iOS presentation surface. Called after
   Render(screen) and before SDL_Flip(screen) so the overlay is scaled
   together with the game. */
void mog_ios_touch_draw(struct SDL_Surface *screen);

#ifdef __cplusplus
}
#endif

#endif /* MOG_IOS_TOUCH_H */
