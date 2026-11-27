/*
  ios_touch.cpp - on-screen touch controls for Maze of Galious on iOS.

  The game reads keyboard state through SDL_GetKeyState() (gamecycle.cpp) and
  reacts to keyboard events. On iOS there is no keyboard, so this overlay maps
  finger touches onto SDL keyboard events:
    - A Genshin-style floating joystick replaces the D-pad: a touch anywhere
      in the left half of the screen spawns the joystick base at the touch
      point; dragging moves the head (clamped inside the base radius) and the
      offset from the base center is quantized to the 4-way direction keys
      (up/down/left/right). A ~12pt dead zone outputs nothing, direction
      switches require a slightly firmer push (hysteresis against flicker),
      and ambiguous near-45° angles keep the previous direction. Releasing the
      finger hides the joystick and releases all four direction keys.
    - The right-side action buttons (sword, sub-weapon, items, pause, escape)
      keep the v2 translucent look and are hit-tested before the joystick
      zone, so they win even when they overlap the left half (ESC corner).

  How it works:
    - SDL2 runs underneath sdl12-compat. Finger events (SDL_FINGERDOWN /
      FINGERMOTION / FINGERUP = 0x700/0x702/0x701) are SDL2 events that
      sdl12-compat does not translate and would silently drop.
    - Two independent capture paths feed one shared handler; both are harmless
      when active simultaneously (button/key press state is idempotent):
      * SDL2 SDL_AddEventWatch via dlopen'd SDL2 (the SDL2 shared library is
        already loaded by sdl12-compat from the same path; linking SDL2
        symbols directly would collide with sdl12-compat's identically named
        SDL 1.2 ABI exports).
      * A UIKit gesture recognizer installed by ios_shim.mm on SDL's view.
        This is a fallback for environments (LiveContainer) where UIKit touch
        delivery to SDL2's own view handling may diverge.
    - On touch we inject an SDL2 SDL_KEYDOWN/SDL_KEYUP through SDL2's
      SDL_PushEvent. sdl12-compat's SDL2 event filter (EventFilter20to12)
      translates it and updates SDL_GetKeyState synchronously at push time,
      exactly like a physical key press.
    - Touch coordinates are window-normalized (0..1). The mapping back onto
      640x400 surface coordinates is computed at runtime from UIScreen (points
      + native pixels, integer-scale math identical to SDL2's) via ios_shim.mm,
      with the old MOG_TOUCH_* env vars (exported by our patched sdl12-compat)
      kept only as a fallback.

  Diagnostic mode (default OFF, MOG_TOUCH_DIAG=1 enables): every active touch
  is drawn as a bright dot at its mapped surface coordinate (green = arrived
  via the SDL2 event watch, orange = arrived via the UIKit fallback), and a
  status line shows per-path event counters and the viewport geometry used
  for the mapping. If touches land offset from where fingers actually are,
  the mapping is wrong; if no dots appear at all, touch delivery is broken
  upstream.

  Buttons and the joystick are translucent dark shapes with a light outline.
  The surface is 8-bit palettized with no alpha channel, so translucency is
  faked by per-pixel blending against the current framebuffer through a
  precomputed 256-entry palette LUT.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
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
/* Layout, in 640x400 surface coordinates.
   The left half (x < JOY_ZONE_X) is the floating-joystick zone; the right
   action cluster and the two top-corner buttons are hit-tested first and
   always win over the joystick. */

enum { ARROW_NONE = 0, ARROW_UP, ARROW_DOWN, ARROW_LEFT, ARROW_RIGHT };
enum { SHAPE_CIRCLE = 0, SHAPE_RRECT };

/* Joystick geometry, in points (converted to surface px at runtime through
   the current points-per-surface-pixel scale). */
#define JOY_ZONE_X      320     /* left half of the 640px surface        */
#define JOY_BASE_R_PTS  56.0    /* base ring radius                      */
#define JOY_HEAD_R_PTS  24.0    /* solid head radius                     */
#define JOY_DEAD_PTS    12.0    /* dead zone: no direction output        */
#define JOY_HYST_PTS     8.0    /* extra radius required to switch dir   */
#define JOY_AXIS_MARGIN_PTS 6.0 /* near-45° ambiguity margin             */

typedef struct {
    SDL_Rect hit;   /* hit area, generous; drawing uses the shape params */
    int shape;
    int scancode;   /* SDL2 scancode to inject */
    int sym;        /* SDL2 keycode to inject */
    const char *label;
    int pressed;
} TouchButton;

static TouchButton Buttons[] = {
    /* right action cluster: translucent circles */
    {{517, 292, 68, 68}, SHAPE_CIRCLE, MOG_SCAN_SPACE,  MOG_KC_SPACE,  "ATK", 0},  /* sword / start */
    {{566, 212, 60, 60}, SHAPE_CIRCLE, MOG_SCAN_M,      MOG_KC_M,      "SUB", 0},  /* sub-weapon    */
    {{498, 212, 60, 60}, SHAPE_CIRCLE, MOG_SCAN_F1,     MOG_KC_F1,     "ITM", 0},  /* item screen   */
    /* top corners: rounded rects */
    {{564,  24, 64, 40}, SHAPE_RRECT,  MOG_SCAN_F2,     MOG_KC_F2,     "PSE", 0},  /* pause         */
    {{ 12,  24, 64, 40}, SHAPE_RRECT,  MOG_SCAN_ESCAPE, MOG_KC_ESCAPE, "ESC", 0},  /* back to title */
};
#define N_BUTTONS (sizeof(Buttons) / sizeof(Buttons[0]))

/* The four direction outputs the joystick drives. */
typedef struct {
    int scancode;
    int sym;
    int pressed;
} DirKey;

static DirKey DirKeys[4];  /* indexed by ARROW_* - 1 */

/* Floating joystick state: one finger owns it; the base stays where the
   finger went down, the head follows the drag clamped inside the base. */
static struct {
    int active;
    int slot;          /* index into TouchSlots, -1 when inactive */
    int baseX, baseY;  /* base center, surface coords */
    int headX, headY;  /* head center, clamped */
    int dir;           /* ARROW_* currently output */
} Joy = { 0, -1, 0, 0, 0, 0, ARROW_NONE };

/* ------------------------------------------------------------------ */
/* minimal 3x5 pixel font (bit 2 is the leftmost column) */

static const unsigned char Font[][5] = {
    {0x7,0x5,0x5,0x5,0x7},  /* 0 */
    {0x2,0x2,0x2,0x2,0x2},  /* 1 */
    {0x7,0x1,0x7,0x4,0x7},  /* 2 */
    {0x7,0x1,0x7,0x1,0x7},  /* 3 */
    {0x5,0x5,0x7,0x1,0x1},  /* 4 */
    {0x7,0x4,0x7,0x1,0x7},  /* 5 */
    {0x7,0x4,0x7,0x5,0x7},  /* 6 */
    {0x7,0x1,0x1,0x2,0x2},  /* 7 */
    {0x7,0x5,0x7,0x5,0x7},  /* 8 */
    {0x7,0x5,0x7,0x1,0x7},  /* 9 */
    {0x0,0x2,0x0,0x2,0x0},  /* : */
    {0x0,0x0,0x0,0x2,0x6},  /* , */
    {0x2,0x5,0x7,0x5,0x5},  /* A */
    {0x6,0x5,0x6,0x5,0x6},  /* B */
    {0x3,0x4,0x4,0x4,0x3},  /* C */
    {0x6,0x5,0x5,0x5,0x6},  /* D */
    {0x7,0x4,0x6,0x4,0x7},  /* E */
    {0x7,0x4,0x6,0x4,0x4},  /* F */
    {0x3,0x4,0x5,0x5,0x3},  /* G */
    {0x7,0x2,0x2,0x2,0x7},  /* I */
    {0x5,0x5,0x6,0x5,0x5},  /* K */
    {0x4,0x4,0x4,0x4,0x7},  /* L */
    {0x5,0x7,0x7,0x5,0x5},  /* M */
    {0x6,0x5,0x6,0x4,0x4},  /* P */
    {0x3,0x4,0x2,0x1,0x6},  /* S */
    {0x7,0x2,0x2,0x2,0x2},  /* T */
    {0x5,0x5,0x5,0x5,0x7},  /* U */
    {0x5,0x5,0x5,0x5,0x2},  /* V */
    {0x5,0x5,0x5,0x7,0x5},  /* W */
    {0x5,0x5,0x2,0x5,0x5},  /* X */
};
static const char FontChars[] = "0123456789:,ABCDEFGIKLMPSTUVWX";
#define FONT_SCALE 2  /* each font pixel becomes a 2x2 block */

/* ------------------------------------------------------------------ */

static SDL2_AddEventWatchFn SDL2_AddEventWatch = NULL;
static SDL2_PushEventFn SDL2_PushEvent = NULL;
static int TouchReady = 0;      /* SDL2 event API available */
static int OverlayReady = 0;    /* draw path usable even without SDL2 */
static int DiagEnabled = 1;

/* palette-derived colors (computed lazily in the draw pass) */
static Uint8 LUTFill[256], LUTPress[256];
static Uint32 ColBorder, ColBorderPress, ColGlyph;
static Uint8 ColBorderI, ColBorderPressI, ColGlyphI;
static Uint8 ColDotSDL2I, ColDotUIKI, ColStatusI;
static int ColorsReady = 0;

/* diagnostics: per-path event counters + last geometry used */
static int CountSDL2 = 0, CountUIK = 0;
static double GeoK = 0, GeoVPX = 0, GeoVPY = 0;
static char GeoSource = '?';   /* 'U' = UIKit metrics, 'E' = env fallback */

#define MAX_TOUCH_SLOTS 10
static struct {
    long long fingerId;
    int button;   /* -1 = not on a button */
    int joy;      /* 1 = this slot owns the floating joystick */
    int x, y;     /* last mapped surface position (debug dot) */
    int source;   /* 0 = SDL2 event watch, 1 = UIKit fallback */
} TouchSlots[MAX_TOUCH_SLOTS];

/* ------------------------------------------------------------------ */
/* coordinate mapping */

/* Map a window-normalized touch position onto 640x400 surface coordinates.
   Primary source: UIScreen metrics via ios_shim.mm (rotation-aware window
   points + native pixels + SDL2's integer-scale math). Fallback: the
   MOG_TOUCH_* env vars exported by the patched sdl12-compat. */
static int
map_point(double xn, double yn, int *outx, int *outy)
{
    MOGTouchMetrics m;
    double px, py, vpx, vpy, scale;

    mog_ios_get_metrics(&m);
    if (m.ok && m.winW > 0 && m.winH > 0 && m.scalePts > 0) {
        px = xn * m.winW;
        py = yn * m.winH;
        vpx = m.vpX;
        vpy = m.vpY;
        scale = m.scalePts;
        GeoSource = 'U';
    } else {
        const char *winw_s = getenv("MOG_TOUCH_WINW");
        const char *winh_s = getenv("MOG_TOUCH_WINH");
        const char *vpx_s = getenv("MOG_TOUCH_VPX");
        const char *vpy_s = getenv("MOG_TOUCH_VPY");
        const char *scale_s = getenv("MOG_TOUCH_SCALEPTS");
        double winw, winh;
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
        px = xn * winw;
        py = yn * winh;
        GeoSource = 'E';
    }

    *outx = (int)((px - vpx) / scale);
    *outy = (int)((py - vpy) / scale);
    GeoK = scale;
    GeoVPX = vpx;
    GeoVPY = vpy;
    return 1;
}

/* ------------------------------------------------------------------ */
/* shared finger handling (SDL2 event watch + UIKit fallback) */

static int
hit_button(int x, int y)
{
    int i;
    for (i = 0; i < (int)N_BUTTONS; i++) {
        if (x >= Buttons[i].hit.x && x < Buttons[i].hit.x + Buttons[i].hit.w &&
            y >= Buttons[i].hit.y && y < Buttons[i].hit.y + Buttons[i].hit.h) {
            return i;
        }
    }
    return -1;
}

static void
push_key_event(int scancode, int sym, int down)
{
    SDL2_Event ev;
    if (SDL2_PushEvent == NULL) {
        return;
    }
    memset(&ev, 0, sizeof(ev));
    ev.key.type = down ? SDL2_KEYDOWN : SDL2_KEYUP;
    ev.key.windowID = 1;
    ev.key.state = down ? 1 : 0;  /* SDL_PRESSED / SDL_RELEASED */
    ev.key.repeat = 0;
    ev.key.scancode = scancode;
    ev.key.sym = sym;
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
            push_key_event(Buttons[index].scancode, Buttons[index].sym, 1);
        }
    } else {
        if (Buttons[index].pressed) {
            Buttons[index].pressed = 0;
            push_key_event(Buttons[index].scancode, Buttons[index].sym, 0);
        }
    }
}

static void
press_dir(int arrow, int down)
{
    DirKey *k;
    if (arrow <= ARROW_NONE || arrow > ARROW_RIGHT) {
        return;
    }
    k = &DirKeys[arrow - 1];
    if (down && !k->pressed) {
        k->pressed = 1;
        push_key_event(k->scancode, k->sym, 1);
    } else if (!down && k->pressed) {
        k->pressed = 0;
        push_key_event(k->scancode, k->sym, 0);
    }
}

/* Drive the joystick's 4-way output: exactly the new direction is pressed,
   everything else is released. ARROW_NONE releases all four. */
static void
joy_set_dir(int dir)
{
    int a;
    Joy.dir = dir;
    for (a = ARROW_UP; a <= ARROW_RIGHT; a++) {
        press_dir(a, a == dir);
    }
}

/* Joystick geometry helpers: sizes are specified in points and converted to
   surface pixels through the current mapping scale (GeoK; 0 before the first
   successful mapping, fall back to 1:1). */
static double
joy_pts(double pts)
{
    return GeoK > 0 ? pts / GeoK : pts;
}

/* Update the joystick from a new finger position in surface coords:
   clamp the head inside the base, quantize the offset to the 4-way
   direction with dead zone + switch hysteresis. */
static void
joy_move(int x, int y)
{
    double dx = x - Joy.baseX;
    double dy = y - Joy.baseY;
    double r = sqrt(dx * dx + dy * dy);
    double dead = joy_pts(JOY_DEAD_PTS);
    double travel = joy_pts(JOY_BASE_R_PTS - JOY_HEAD_R_PTS);
    int cand;

    /* head follows the finger, clamped inside the base ring */
    if (r > travel && r > 0) {
        Joy.headX = Joy.baseX + (int)(dx / r * travel);
        Joy.headY = Joy.baseY + (int)(dy / r * travel);
    } else {
        Joy.headX = x;
        Joy.headY = y;
    }

    if (r < dead) {
        joy_set_dir(ARROW_NONE);
        return;
    }

    /* dominant axis; near-45° angles are ambiguous and keep the current
       direction so the output does not flicker on the diagonal boundary */
    {
        double adx = fabs(dx), ady = fabs(dy);
        double margin = joy_pts(JOY_AXIS_MARGIN_PTS);
        if (adx > ady + margin) {
            cand = dx > 0 ? ARROW_RIGHT : ARROW_LEFT;
        } else if (ady > adx + margin) {
            cand = dy > 0 ? ARROW_DOWN : ARROW_UP;
        } else {
            return;  /* ambiguous: keep Joy.dir */
        }
    }

    if (Joy.dir == ARROW_NONE || cand == Joy.dir) {
        joy_set_dir(cand);
    } else if (r >= dead + joy_pts(JOY_HYST_PTS)) {
        /* switching direction needs a slightly firmer push */
        joy_set_dir(cand);
    }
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

/* phase: 0 = down, 1 = motion, 2 = up */
static void
handle_finger(int phase, double xn, double yn, long long fingerId, int source)
{
    int x, y, btn, slot;

    switch (phase) {
    case 0:
        if (!map_point(xn, yn, &x, &y)) {
            return;
        }
        btn = hit_button(x, y);
        slot = find_touch_slot(-1);  /* free slot */
        if (slot >= 0) {
            TouchSlots[slot].fingerId = fingerId;
            TouchSlots[slot].button = btn;
            TouchSlots[slot].joy = 0;
            TouchSlots[slot].x = x;
            TouchSlots[slot].y = y;
            TouchSlots[slot].source = source;
        }
        if (btn >= 0) {
            press_button(btn, 1);
        } else if (x < JOY_ZONE_X && !Joy.active && slot >= 0) {
            /* floating joystick: the base appears where the finger landed */
            Joy.active = 1;
            Joy.slot = slot;
            Joy.baseX = Joy.headX = x;
            Joy.baseY = Joy.headY = y;
            Joy.dir = ARROW_NONE;
            TouchSlots[slot].joy = 1;
        }
        break;

    case 1:
        slot = find_touch_slot(fingerId);
        if (slot < 0 || !map_point(xn, yn, &x, &y)) {
            break;
        }
        TouchSlots[slot].x = x;
        TouchSlots[slot].y = y;
        if (TouchSlots[slot].joy) {
            joy_move(x, y);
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

    case 2:
        slot = find_touch_slot(fingerId);
        if (slot >= 0) {
            if (TouchSlots[slot].joy) {
                joy_set_dir(ARROW_NONE);
                Joy.active = 0;
                Joy.slot = -1;
                TouchSlots[slot].joy = 0;
            }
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
}

static int SDLCALL
FingerWatch(void *userdata, SDL2_Event *ev)
{
    (void)userdata;

    if (!TouchReady) {
        return 1;
    }

    switch (ev->type) {
    case SDL2_FINGERDOWN:
        CountSDL2++;
        handle_finger(0, ev->tfinger.x, ev->tfinger.y, ev->tfinger.fingerId, 0);
        break;
    case SDL2_FINGERMOTION:
        CountSDL2++;
        handle_finger(1, ev->tfinger.x, ev->tfinger.y, ev->tfinger.fingerId, 0);
        break;
    case SDL2_FINGERUP:
        CountSDL2++;
        handle_finger(2, ev->tfinger.x, ev->tfinger.y, ev->tfinger.fingerId, 0);
        break;
    default:
        break;
    }

    return 1;  /* keep the event for anyone else */
}

/* UIKit fallback entry point (called from ios_shim.mm's gesture recognizer).
   phase: 0=began, 1=moved, 2=ended, 3=cancelled. */
void
mog_ios_uikit_touch_cb(int phase, double x, double y, long long fingerId)
{
    CountUIK++;
    handle_finger(phase == 3 ? 2 : phase, x, y, fingerId, 1);
}

/* ------------------------------------------------------------------ */
/* 8-bit surface drawing helpers (locked direct pixel access) */

static SDL_Surface *DrawSurf = NULL;

static void
put_px(int x, int y, Uint8 v)
{
    Uint8 *row;
    if (x < 0 || y < 0 || x >= DrawSurf->w || y >= DrawSurf->h) {
        return;
    }
    row = (Uint8 *)DrawSurf->pixels + y * DrawSurf->pitch;
    row[x] = v;
}

static void
blend_px(int x, int y, const Uint8 *lut)
{
    Uint8 *row;
    if (x < 0 || y < 0 || x >= DrawSurf->w || y >= DrawSurf->h) {
        return;
    }
    row = (Uint8 *)DrawSurf->pixels + y * DrawSurf->pitch;
    row[x] = lut[row[x]];
}

static void
build_lut(SDL_Surface *screen, Uint8 *lut, int r, int g, int b, int alpha)
{
    int i, n = 256;
    if (screen->format->palette != NULL) {
        n = screen->format->palette->ncolors;
    }
    for (i = 0; i < 256; i++) {
        if (i < n && screen->format->palette != NULL) {
            SDL_Color c = screen->format->palette->colors[i];
            Uint8 br = (Uint8)((c.r * (256 - alpha) + r * alpha) >> 8);
            Uint8 bg = (Uint8)((c.g * (256 - alpha) + g * alpha) >> 8);
            Uint8 bb = (Uint8)((c.b * (256 - alpha) + b * alpha) >> 8);
            lut[i] = (Uint8)SDL_MapRGB(screen->format, br, bg, bb);
        } else {
            lut[i] = (Uint8)i;
        }
    }
}

static void
draw_rect(int x, int y, int w, int h, Uint8 v)
{
    int xx, yy;
    for (yy = 0; yy < h; yy++) {
        for (xx = 0; xx < w; xx++) {
            put_px(x + xx, y + yy, v);
        }
    }
}

static void
draw_glyph(int x, int y, int ch, Uint8 v)
{
    const char *p = strchr(FontChars, ch);
    int gi, r, b;
    if (!p) {
        return;
    }
    gi = (int)(p - FontChars);
    for (r = 0; r < 5; r++) {
        for (b = 0; b < 3; b++) {
            if ((Font[gi][r] >> b) & 1) {
                draw_rect(x + (2 - b) * FONT_SCALE, y + r * FONT_SCALE,
                          FONT_SCALE, FONT_SCALE, v);
            }
        }
    }
}

static void
draw_label(const SDL_Rect *area, const char *label, Uint8 v)
{
    int len = (int)strlen(label);
    int w = len * 4 * FONT_SCALE - FONT_SCALE;  /* 3px glyph + 1px gap */
    int h = 5 * FONT_SCALE;
    int x = area->x + (area->w - w) / 2;
    int y = area->y + (area->h - h) / 2;
    int i;
    for (i = 0; i < len; i++) {
        draw_glyph(x + i * 4 * FONT_SCALE, y, label[i], v);
    }
}

static void
draw_text(int x, int y, const char *text, Uint8 v)
{
    int i;
    for (i = 0; text[i]; i++) {
        draw_glyph(x + i * 4 * FONT_SCALE, y, text[i], v);
    }
}

/* signed distance to a rounded box centered at (cx,cy) with half extents
   hw/hh and corner radius r; negative inside */
static double
sd_rbox(double px, double py, double cx, double cy, double hw, double hh, double r)
{
    double qx = fabs(px - cx) - (hw - r);
    double qy = fabs(py - cy) - (hh - r);
    double ax = qx > 0 ? qx : 0;
    double ay = qy > 0 ? qy : 0;
    double m = qx > qy ? qx : qy;
    return sqrt(ax * ax + ay * ay) + (m < 0 ? m : 0) - r;
}

/* Fill + outline a shape described by an SDF over its bounding box. */
static void
draw_sd_shape(double (*sd)(double, double, const void *), const void *ctx,
              int x0, int y0, int x1, int y1,
              const Uint8 *fillLUT, Uint8 border)
{
    int xx, yy;
    for (yy = y0; yy < y1; yy++) {
        for (xx = x0; xx < x1; xx++) {
            double d = sd(xx + 0.5, yy + 0.5, ctx);
            if (d >= -2.6 && d < 0) {
                put_px(xx, yy, border);
            } else if (d < 0) {
                blend_px(xx, yy, fillLUT);
            }
        }
    }
}

static double
sd_circle(double px, double py, const void *ctx)
{
    const SDL_Rect *r = (const SDL_Rect *)ctx;
    double cx = r->x + r->w / 2.0;
    double cy = r->y + r->h / 2.0;
    double rad = (r->w < r->h ? r->w : r->h) / 2.0 - 3;
    double dx = px - cx, dy = py - cy;
    return sqrt(dx * dx + dy * dy) - rad;
}

static double
sd_rrect(double px, double py, const void *ctx)
{
    const SDL_Rect *r = (const SDL_Rect *)ctx;
    double cx = r->x + r->w / 2.0;
    double cy = r->y + r->h / 2.0;
    return sd_rbox(px, py, cx, cy, r->w / 2.0, r->h / 2.0, 10);
}

/* ------------------------------------------------------------------ */
/* overlay rendering */

/* Genshin-style floating joystick: translucent ring base (only while a
   finger holds it) plus a solid head that follows the drag. Same palette
   treatment as the action buttons: dark translucent fill, light outline,
   brighter border while a direction is engaged. */
static void
draw_joystick(void)
{
    int xx, yy;
    double R, hr, travel;
    Uint8 headBorder;

    if (!Joy.active) {
        return;
    }
    R = joy_pts(JOY_BASE_R_PTS);
    hr = joy_pts(JOY_HEAD_R_PTS);
    travel = R - hr;
    if (travel < 0) {
        travel = 0;
    }

    /* base: translucent fill disc + light ring outline */
    for (yy = (int)(Joy.baseY - R - 2); yy <= (int)(Joy.baseY + R + 2); yy++) {
        for (xx = (int)(Joy.baseX - R - 2); xx <= (int)(Joy.baseX + R + 2); xx++) {
            double dx = xx + 0.5 - Joy.baseX;
            double dy = yy + 0.5 - Joy.baseY;
            double d = sqrt(dx * dx + dy * dy) - R;
            if (d >= -2.6 && d < 0.6) {
                put_px(xx, yy, ColBorderI);
            } else if (d < -2.6) {
                blend_px(xx, yy, LUTFill);
            }
        }
    }

    /* head: solid light disc; the border brightens once a direction is on */
    headBorder = Joy.dir != ARROW_NONE ? ColBorderPressI : ColBorderI;
    for (yy = (int)(Joy.headY - hr - 2); yy <= (int)(Joy.headY + hr + 2); yy++) {
        for (xx = (int)(Joy.headX - hr - 2); xx <= (int)(Joy.headX + hr + 2); xx++) {
            double dx = xx + 0.5 - Joy.headX;
            double dy = yy + 0.5 - Joy.headY;
            double d = sqrt(dx * dx + dy * dy) - hr;
            if (d >= -2.2 && d < 0.6) {
                put_px(xx, yy, headBorder);
            } else if (d < -2.2) {
                put_px(xx, yy, ColGlyphI);
            }
        }
    }
}

static void
draw_action_button(TouchButton *btn)
{
    Uint8 border = btn->pressed ? ColBorderPressI : ColBorderI;
    const Uint8 *lut = btn->pressed ? LUTPress : LUTFill;
    Uint8 glyph = btn->pressed ? ColBorderPressI : ColGlyphI;

    if (btn->shape == SHAPE_CIRCLE) {
        draw_sd_shape(sd_circle, &btn->hit,
                      btn->hit.x, btn->hit.y,
                      btn->hit.x + btn->hit.w, btn->hit.y + btn->hit.h,
                      lut, border);
    } else {
        draw_sd_shape(sd_rrect, &btn->hit,
                      btn->hit.x, btn->hit.y,
                      btn->hit.x + btn->hit.w, btn->hit.y + btn->hit.h,
                      lut, border);
    }
    if (btn->label[0]) {
        draw_label(&btn->hit, btn->label, glyph);
    }
}

static void
draw_debug(SDL_Surface *screen)
{
    int i;
    char status[64];
    int w, x;

    if (!DiagEnabled) {
        return;
    }

    /* one bright dot per active touch at its mapped surface coordinate:
       green = SDL2 event watch path, orange = UIKit fallback path */
    for (i = 0; i < MAX_TOUCH_SLOTS; i++) {
        if (TouchSlots[i].fingerId != -1) {
            draw_rect(TouchSlots[i].x - 3, TouchSlots[i].y - 3, 7, 7,
                      TouchSlots[i].source == 0 ? ColDotSDL2I : ColDotUIKI);
        }
    }

    /* status line: per-path counters + geometry actually used for mapping */
    snprintf(status, sizeof(status), "S%d U%d K%dG%d,%d%c",
             CountSDL2, CountUIK, (int)GeoK,
             (int)GeoVPX, (int)GeoVPY, GeoSource);
    w = (int)strlen(status) * 4 * FONT_SCALE - FONT_SCALE;
    x = (screen->w - w) / 2;
    draw_text(x, 4, status, ColStatusI);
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
        TouchSlots[i].joy = 0;
    }

    /* the four direction keys the joystick drives */
    DirKeys[ARROW_UP - 1].scancode = MOG_SCAN_UP;
    DirKeys[ARROW_UP - 1].sym = MOG_KC_UP;
    DirKeys[ARROW_DOWN - 1].scancode = MOG_SCAN_DOWN;
    DirKeys[ARROW_DOWN - 1].sym = MOG_KC_DOWN;
    DirKeys[ARROW_LEFT - 1].scancode = MOG_SCAN_LEFT;
    DirKeys[ARROW_LEFT - 1].sym = MOG_KC_LEFT;
    DirKeys[ARROW_RIGHT - 1].scancode = MOG_SCAN_RIGHT;
    DirKeys[ARROW_RIGHT - 1].sym = MOG_KC_RIGHT;

    /* touch diagnostics (dots + status line) are OFF by default now that
       the touch path is confirmed; set MOG_TOUCH_DIAG=1 to re-enable */
    {
        const char *d = getenv("MOG_TOUCH_DIAG");
        DiagEnabled = (d != NULL && strcmp(d, "1") == 0) ? 1 : 0;
    }

    /* SDL2 is already loaded by sdl12-compat from this exact path; dlopen
       returns the same handle and avoids any link-time symbol collision. */
    sdl2 = dlopen("@executable_path/libSDL2-2.0.0.dylib", RTLD_NOW);
    if (sdl2 != NULL) {
        SDL2_AddEventWatch = (SDL2_AddEventWatchFn)dlsym(sdl2, "SDL_AddEventWatch");
        SDL2_PushEvent = (SDL2_PushEventFn)dlsym(sdl2, "SDL_PushEvent");
        if (SDL2_AddEventWatch != NULL && SDL2_PushEvent != NULL) {
            SDL2_AddEventWatch(FingerWatch, NULL);
            TouchReady = 1;
            fprintf(stderr, "ios_touch: SDL2 event watch ready\n");
        } else {
            fprintf(stderr, "ios_touch: SDL2 event API not found\n");
        }
    } else {
        fprintf(stderr, "ios_touch: cannot dlopen SDL2: %s\n", dlerror());
    }

    /* UIKit-level fallback observer (no-op if the SDL2 path delivers). */
    mog_ios_uikit_touch_install();

    OverlayReady = 1;
}

void
mog_ios_touch_draw(SDL_Surface *screen)
{
    int i;

    if (!OverlayReady) {
        return;
    }

    /* keep retrying until SDL's window exists (idempotent once installed) */
    mog_ios_uikit_touch_install();

    if (!ColorsReady) {
        build_lut(screen, LUTFill, 20, 24, 32, 120);
        build_lut(screen, LUTPress, 70, 130, 255, 170);
        ColBorder = SDL_MapRGB(screen->format, 190, 195, 205);
        ColBorderPress = SDL_MapRGB(screen->format, 255, 255, 255);
        ColGlyph = SDL_MapRGB(screen->format, 230, 230, 235);
        ColBorderI = (Uint8)ColBorder;
        ColBorderPressI = (Uint8)ColBorderPress;
        ColGlyphI = (Uint8)ColGlyph;
        ColDotSDL2I = (Uint8)SDL_MapRGB(screen->format, 60, 255, 120);
        ColDotUIKI = (Uint8)SDL_MapRGB(screen->format, 255, 170, 40);
        ColStatusI = (Uint8)SDL_MapRGB(screen->format, 255, 225, 120);
        ColorsReady = 1;
    }

    /* refresh the geometry line even with no touches, so the diagnostic
       status reflects the current window/viewport */
    {
        int gx, gy;
        map_point(0, 0, &gx, &gy);
    }

    if (SDL_LockSurface(screen) < 0) {
        return;
    }
    DrawSurf = screen;

    draw_joystick();
    for (i = 0; i < (int)N_BUTTONS; i++) {
        draw_action_button(&Buttons[i]);
    }
    draw_debug(screen);

    DrawSurf = NULL;
    SDL_UnlockSurface(screen);
}
