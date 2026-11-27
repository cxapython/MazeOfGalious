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
