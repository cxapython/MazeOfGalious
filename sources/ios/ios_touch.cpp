/*
  ios_touch.cpp - on-screen virtual buttons for Maze of Galious on iOS.

  The game reads keyboard state through SDL_GetKeyState() (gamecycle.cpp) and
  reacts to keyboard events. On iOS there is no keyboard, so this overlay
  draws a left D-pad (arrows) and right action buttons (sword, sub-weapon,
  items, pause, escape) onto the 640x400 game surface and maps finger touches
  onto SDL 1.2 keyboard events.

  How it works:
    - SDL2 runs underneath sdl12-compat. Finger events (SDL_FINGERDOWN /
      FINGERMOTION / FINGERUP = 0x700/0x702/0x701) are SDL2 events that
      sdl12-compat does not translate and would silently drop.
    - We register an SDL2 event watch so we see every finger event during
      SDL_PumpEvents. The SDL2 shared library is dlopen'd explicitly (it is
      already loaded by sdl12-compat from the same path) because linking SDL2
      symbols directly would collide with sdl12-compat's identically named
      SDL 1.2 ABI exports.
    - On touch we inject an SDL2 SDL_KEYDOWN/SDL_KEYUP through SDL2's
      SDL_PushEvent. sdl12-compat's SDL2 event filter (EventFilter20to12)
      translates it and updates SDL_GetKeyState synchronously at push time,
      exactly like a physical key press.
    - Touch coordinates are normalized (0..1) window points. Our patched
      sdl12-compat exports the integer-scaled viewport as env vars
      (MOG_TOUCH_WINW/WINH window size in points, MOG_TOUCH_VPX/VPY viewport
      origin in points, MOG_TOUCH_SCALEPTS scale in points), letting us map a
      finger position back onto 640x400 surface coordinates and hit-test the
      buttons below.

  Buttons are opaque dark gray with a light border: the 8-bit palettized
  surface has no alpha channel, so true translucency is not possible here.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include "SDL.h"
#include "ios_touch.h"

/* ------------------------------------------------------------------ */
/* SDL2 ABI mirrors (SDL2 headers cannot be included alongside SDL 1.2) */

#define SDL2_FINGERDOWN   0x700
#define SDL2_FINGERUP     0x701
#define SDL2_FINGERMOTION 0x702
#define SDL2_KEYDOWN      0x300
#define SDL2_KEYUP        0x301

typedef union {
    unsigned int type;
    struct {
        unsigned int type;
        unsigned int timestamp;
        long long touchId;
        long long fingerId;
        float x, y, dx, dy, pressure;
        unsigned int windowID;
    } tfinger;
    struct {
        unsigned int type;
        unsigned int timestamp;
        unsigned int windowID;
        unsigned char state;
        unsigned char repeat;
        unsigned char padding2;
        unsigned char padding3;
        int scancode;          /* SDL_Scancode */
        int sym;               /* SDL_Keycode */
        unsigned short mod;
        unsigned short unused16;
        unsigned int unused;
    } key;
    unsigned char padding[56];
} SDL2_Event;

typedef int (*SDL2_EventFilter)(void *userdata, SDL2_Event *event);
typedef void (*SDL2_AddEventWatchFn)(SDL2_EventFilter filter, void *userdata);
typedef int (*SDL2_PushEventFn)(SDL2_Event *event);

/* SDL2 scancodes / keycodes for the keys we inject. The SDL2 values are
   required because sdl12-compat's SDL_GetKeyState is fed exclusively by SDL2
   keyboard events (its EventFilter20to12), so an SDL 1.2 SDL_KEYDOWN pushed
   into the 1.2 event queue would leave KeyState untouched and the game would
   never see the press. Injecting the SDL2 event makes the filter update
   KeyState synchronously during SDL2's SDL_PushEvent. */
enum {
    MOG_SCAN_UP    = 82,  MOG_SCAN_DOWN = 81, MOG_SCAN_LEFT = 80,
    MOG_SCAN_RIGHT = 79,  MOG_SCAN_SPACE = 44, MOG_SCAN_M = 16,
    MOG_SCAN_F1    = 58,  MOG_SCAN_F2   = 59, MOG_SCAN_ESCAPE = 41
};
enum {
    MOG_KC_UP    = 0x40000052, MOG_KC_DOWN = 0x40000051,
    MOG_KC_LEFT  = 0x40000050, MOG_KC_RIGHT = 0x4000004F,
    MOG_KC_SPACE = 32,         MOG_KC_M = 109,
    MOG_KC_F1    = 0x4000003A, MOG_KC_F2 = 0x4000003B,
    MOG_KC_ESCAPE = 27
};

/* ------------------------------------------------------------------ */
/* Button layout, in 640x400 surface coordinates */

enum { ARROW_NONE = 0, ARROW_UP, ARROW_DOWN, ARROW_LEFT, ARROW_RIGHT };

typedef struct {
    SDL_Rect r;
    int scancode;   /* SDL2 scancode to inject */
    int sym;        /* SDL2 keycode to inject */
    const char *label;
    int arrow;
    int pressed;
} TouchButton;

static TouchButton Buttons[] = {
    /* left D-pad: cross centered on (110, 320) */
    {{ 81, 254, 58, 58}, MOG_SCAN_UP,     MOG_KC_UP,     "", ARROW_UP,    0},
    {{ 81, 328, 58, 58}, MOG_SCAN_DOWN,   MOG_KC_DOWN,   "", ARROW_DOWN,  0},
    {{ 15, 291, 58, 58}, MOG_SCAN_LEFT,   MOG_KC_LEFT,   "", ARROW_LEFT,  0},
    {{147, 291, 58, 58}, MOG_SCAN_RIGHT,  MOG_KC_RIGHT,  "", ARROW_RIGHT, 0},
    /* right action cluster */
    {{515, 290, 72, 72}, MOG_SCAN_SPACE,  MOG_KC_SPACE,  "ATK", ARROW_NONE, 0},  /* sword / start */
    {{568, 214, 56, 56}, MOG_SCAN_M,      MOG_KC_M,      "SUB", ARROW_NONE, 0},  /* sub-weapon    */
    {{500, 214, 56, 56}, MOG_SCAN_F1,     MOG_KC_F1,     "ITM", ARROW_NONE, 0},  /* item screen   */
    /* top corners */
    {{568,  24, 56, 40}, MOG_SCAN_F2,     MOG_KC_F2,     "PSE", ARROW_NONE, 0},  /* pause         */
    {{ 16,  24, 56, 40}, MOG_SCAN_ESCAPE, MOG_KC_ESCAPE, "ESC", ARROW_NONE, 0},  /* back to title */
};
#define N_BUTTONS (sizeof(Buttons) / sizeof(Buttons[0]))

/* ------------------------------------------------------------------ */
/* minimal 3x5 pixel font for the button labels */

static const unsigned char Font[][5] = {
    {0x2,0x5,0x7,0x5,0x5},  /* A */
    {0x6,0x5,0x6,0x5,0x6},  /* B */
    {0x3,0x4,0x4,0x4,0x3},  /* C */
    {0x7,0x4,0x6,0x4,0x7},  /* E */
    {0x7,0x2,0x2,0x2,0x7},  /* I */
    {0x5,0x5,0x6,0x5,0x5},  /* K */
    {0x5,0x7,0x7,0x5,0x5},  /* M */
    {0x6,0x5,0x6,0x4,0x4},  /* P */
    {0x3,0x4,0x2,0x1,0x6},  /* S */
    {0x7,0x2,0x2,0x2,0x2},  /* T */
    {0x5,0x5,0x5,0x5,0x7},  /* U */
};
static const char FontChars[] = "ABCEIKMPSTU";
#define FONT_SCALE 2  /* each font pixel becomes a 2x2 block */

/* ------------------------------------------------------------------ */

static SDL2_AddEventWatchFn SDL2_AddEventWatch = NULL;
static SDL2_PushEventFn SDL2_PushEvent = NULL;
static int TouchReady = 0;

static Uint32 ColorFill, ColorFillPressed, ColorBorder, ColorGlyph;
static int ColorsReady = 0;

#define MAX_TOUCH_SLOTS 10
static struct {
    long long fingerId;
    int button;   /* -1 = not on a button */
} TouchSlots[MAX_TOUCH_SLOTS];

/* ------------------------------------------------------------------ */

static int
hit_button(int x, int y)
{
    int i;
    for (i = 0; i < (int)N_BUTTONS; i++) {
        if (x >= Buttons[i].r.x && x < Buttons[i].r.x + Buttons[i].r.w &&
            y >= Buttons[i].r.y && y < Buttons[i].r.y + Buttons[i].r.h) {
            return i;
        }
    }
    return -1;
}

static void
push_key(const TouchButton *btn, int down)
{
    SDL2_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.key.type = down ? SDL2_KEYDOWN : SDL2_KEYUP;
    ev.key.windowID = 1;
    ev.key.state = down ? 1 : 0;  /* SDL_PRESSED / SDL_RELEASED */
    ev.key.repeat = 0;
    ev.key.scancode = btn->scancode;
    ev.key.sym = btn->sym;
    ev.key.mod = 0;
    SDL2_PushEvent(&ev);
}

static void
press_button(int index, int down)
{
    if (index < 0 || index >= (int)N_BUTTONS) {
        return;
    }
    if (down) {
        if (!Buttons[index].pressed) {
            Buttons[index].pressed = 1;
            push_key(&Buttons[index], 1);
        }
    } else {
        if (Buttons[index].pressed) {
            Buttons[index].pressed = 0;
            push_key(&Buttons[index], 0);
        }
    }
}

/* Map a normalized touch position onto surface coordinates using the
   viewport geometry our patched sdl12-compat exports. */
static int
touch_to_surface(const SDL2_Event *ev, int *outx, int *outy)
{
    const char *winw_s = getenv("MOG_TOUCH_WINW");
    const char *winh_s = getenv("MOG_TOUCH_WINH");
    const char *vpx_s = getenv("MOG_TOUCH_VPX");
    const char *vpy_s = getenv("MOG_TOUCH_VPY");
    const char *scale_s = getenv("MOG_TOUCH_SCALEPTS");
    double winw, winh, vpx, vpy, scale;
    double px, py;

    if (!winw_s || !winh_s || !vpx_s || !vpy_s || !scale_s) {
        return 0;
    }
    winw = strtod(winw_s, NULL);
    winh = strtod(winh_s, NULL);
    vpx = strtod(vpx_s, NULL);
    vpy = strtod(vpy_s, NULL);
    scale = strtod(scale_s, NULL);
    if (winw <= 0 || winh <= 0 || scale <= 0) {
        return 0;
    }

    px = ev->tfinger.x * winw;
    py = ev->tfinger.y * winh;
    *outx = (int)((px - vpx) / scale);
    *outy = (int)((py - vpy) / scale);
    return 1;
}

static int
find_touch_slot(long long fingerId)
{
    int i;
    for (i = 0; i < MAX_TOUCH_SLOTS; i++) {
        if (TouchSlots[i].fingerId == fingerId) {
            return i;
        }
    }
    return -1;
}

static int SDLCALL
FingerWatch(void *userdata, SDL2_Event *ev)
{
    int x, y, btn, slot;
    (void)userdata;

    if (!TouchReady) {
        return 1;
    }

    switch (ev->type) {
    case SDL2_FINGERDOWN:
        if (!touch_to_surface(ev, &x, &y)) {
            break;
        }
        btn = hit_button(x, y);
        slot = find_touch_slot(-1);  /* free slot */
        if (slot >= 0) {
            TouchSlots[slot].fingerId = ev->tfinger.fingerId;
            TouchSlots[slot].button = btn;
        }
        if (btn >= 0) {
            press_button(btn, 1);
        }
        break;

    case SDL2_FINGERMOTION:
        slot = find_touch_slot(ev->tfinger.fingerId);
        if (slot < 0 || !touch_to_surface(ev, &x, &y)) {
            break;
        }
        btn = hit_button(x, y);
        if (btn != TouchSlots[slot].button) {
            if (TouchSlots[slot].button >= 0) {
                press_button(TouchSlots[slot].button, 0);
            }
            if (btn >= 0) {
                press_button(btn, 1);
            }
            TouchSlots[slot].button = btn;
        }
        break;

    case SDL2_FINGERUP:
        slot = find_touch_slot(ev->tfinger.fingerId);
        if (slot >= 0) {
            if (TouchSlots[slot].button >= 0) {
                press_button(TouchSlots[slot].button, 0);
            }
            TouchSlots[slot].fingerId = -1;
            TouchSlots[slot].button = -1;
        }
        break;

    default:
        break;
    }

    return 1;  /* keep the event for anyone else */
}

/* ------------------------------------------------------------------ */

static void
draw_rect(SDL_Surface *screen, int x, int y, int w, int h, Uint32 color)
{
    SDL_Rect r;
    r.x = (Sint16)x;
    r.y = (Sint16)y;
    r.w = (Uint16)w;
    r.h = (Uint16)h;
    SDL_FillRect(screen, &r, color);
}

static void
draw_glyph(SDL_Surface *screen, int x, int y, int ch, Uint32 color)
{
    const char *p = strchr(FontChars, ch);
    int gi, r, b;
    if (!p) {
        return;
    }
    gi = (int)(p - FontChars);
    for (r = 0; r < 5; r++) {
        for (b = 0; b < 3; b++) {
            /* font table bit 2 is the leftmost column */
            if ((Font[gi][r] >> b) & 1) {
                draw_rect(screen, x + (2 - b) * FONT_SCALE, y + r * FONT_SCALE,
                          FONT_SCALE, FONT_SCALE, color);
            }
        }
    }
}

static void
draw_label(SDL_Surface *screen, const TouchButton *btn, Uint32 color)
{
    int len = (int)strlen(btn->label);
    int w = len * 4 * FONT_SCALE - FONT_SCALE;  /* 3px glyph + 1px gap */
    int h = 5 * FONT_SCALE;
    int x = btn->r.x + (btn->r.w - w) / 2;
    int y = btn->r.y + (btn->r.h - h) / 2;
    int i;
    for (i = 0; i < len; i++) {
        draw_glyph(screen, x + i * 4 * FONT_SCALE, y, btn->label[i], color);
    }
}

static void
draw_arrow(SDL_Surface *screen, const TouchButton *btn, Uint32 color)
{
    int cx = btn->r.x + btn->r.w / 2;
    int cy = btn->r.y + btn->r.h / 2;
    int s = (btn->r.w < btn->r.h ? btn->r.w : btn->r.h) / 2 - 8;
    int dy, dx;
    switch (btn->arrow) {
    case ARROW_UP:
        for (dy = 0; dy < s; dy++) {
            draw_rect(screen, cx - dy, cy - s / 2 + dy, dy * 2 + 1, 1, color);
        }
        break;
    case ARROW_DOWN:
        for (dy = 0; dy < s; dy++) {
            draw_rect(screen, cx - (s - 1 - dy), cy - s / 2 + dy, (s - 1 - dy) * 2 + 1, 1, color);
        }
        break;
    case ARROW_LEFT:
        for (dx = 0; dx < s; dx++) {
            draw_rect(screen, cx - s / 2 + dx, cy - dx, 1, dx * 2 + 1, color);
        }
        break;
    case ARROW_RIGHT:
        for (dx = 0; dx < s; dx++) {
            draw_rect(screen, cx - s / 2 + dx, cy - (s - 1 - dx), 1, (s - 1 - dx) * 2 + 1, color);
        }
        break;
    default:
        break;
    }
}

static void
draw_button(SDL_Surface *screen, const TouchButton *btn)
{
    Uint32 fill = btn->pressed ? ColorFillPressed : ColorFill;
    SDL_Rect r = btn->r;
    SDL_FillRect(screen, &r, fill);
    /* 1px border */
    draw_rect(screen, r.x, r.y, r.w, 1, ColorBorder);
    draw_rect(screen, r.x, r.y + r.h - 1, r.w, 1, ColorBorder);
    draw_rect(screen, r.x, r.y, 1, r.h, ColorBorder);
    draw_rect(screen, r.x + r.w - 1, r.y, 1, r.h, ColorBorder);
    if (btn->arrow != ARROW_NONE) {
        draw_arrow(screen, btn, ColorGlyph);
    } else if (btn->label[0]) {
        draw_label(screen, btn, ColorGlyph);
    }
}

/* ------------------------------------------------------------------ */

void
mog_ios_touch_init(void)
{
    void *sdl2;
    int i;

    for (i = 0; i < MAX_TOUCH_SLOTS; i++) {
        TouchSlots[i].fingerId = -1;
        TouchSlots[i].button = -1;
    }

    /* SDL2 is already loaded by sdl12-compat from this exact path; dlopen
       returns the same handle and avoids any link-time symbol collision. */
    sdl2 = dlopen("@executable_path/libSDL2-2.0.0.dylib", RTLD_NOW);
    if (sdl2 == NULL) {
        fprintf(stderr, "ios_touch: cannot dlopen SDL2: %s\n", dlerror());
        return;
    }
    SDL2_AddEventWatch = (SDL2_AddEventWatchFn)dlsym(sdl2, "SDL_AddEventWatch");
    SDL2_PushEvent = (SDL2_PushEventFn)dlsym(sdl2, "SDL_PushEvent");
    if (SDL2_AddEventWatch == NULL || SDL2_PushEvent == NULL) {
        fprintf(stderr, "ios_touch: SDL2 event API not found\n");
        return;
    }
    SDL2_AddEventWatch(FingerWatch, NULL);
    TouchReady = 1;
    fprintf(stderr, "ios_touch: virtual buttons ready\n");
}

void
mog_ios_touch_draw(SDL_Surface *screen)
{
    int i;
    if (!TouchReady) {
        return;
    }
    if (!ColorsReady) {
        ColorFill = SDL_MapRGB(screen->format, 60, 60, 66);
        ColorFillPressed = SDL_MapRGB(screen->format, 150, 150, 160);
        ColorBorder = SDL_MapRGB(screen->format, 210, 210, 210);
        ColorGlyph = SDL_MapRGB(screen->format, 240, 240, 240);
        ColorsReady = 1;
    }
    for (i = 0; i < (int)N_BUTTONS; i++) {
        draw_button(screen, &Buttons[i]);
    }
}
