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

/* SDL logical pixels to window points; also used by the native text pass. */
struct MogIosCanvasMapping { float x0, y0, sx, sy; };
int mog_ios_canvas_mapping(struct MogIosCanvasMapping *mapping);
int mog_ios_uikit_prepare_overlay(void);

enum { MOG_IOS_TITLE_BUTTON_COUNT = 4, MOG_IOS_TITLE_BUTTON_WIDTH = 120 };
static inline int mog_ios_title_button_left(int width, int index)
{
    const int step = MOG_IOS_TITLE_BUTTON_WIDTH + 12;
    return (width - (step * (MOG_IOS_TITLE_BUTTON_COUNT - 1) + MOG_IOS_TITLE_BUTTON_WIDTH)) / 2 + index * step;
}

/* Appearance only: UIKit draws these without taking part in hit testing. */
enum MogIosControlStyle { MOG_CONTROL_DIRECTION, MOG_CONTROL_ACTION, MOG_CONTROL_PILL };
struct MogIosControlVisual {
    float x, y, width, height;
    const char *label, *symbol;
    enum MogIosControlStyle style;
    int visible, pressed;
};
int mog_ios_uikit_draw_controls(const struct MogIosControlVisual *controls, int count);

/* Registers the SDL2 finger-event watch (via dlopen'd SDL2) and prepares the
   overlay palette. Safe to call once SDL video is up. */
void mog_ios_touch_init(void);
void mog_ios_touch_release_all(void);

/* Updates the native overlay after Render(screen); draws the SDL fallback
   and touch diagnostics on the presentation surface when needed. */
void mog_ios_touch_draw(struct SDL_Surface *screen);

#ifdef __cplusplus
}
#endif

#endif /* MOG_IOS_TOUCH_H */
