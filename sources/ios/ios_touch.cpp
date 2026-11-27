/*
  ios_touch.cpp - on-screen virtual buttons for Maze of Galious on iOS.

  The game reads keyboard state through SDL_GetKeyState() (gamecycle.cpp) and
  reacts to keyboard events. On iOS there is no keyboard, so this overlay
  draws a left D-pad (arrows) and right action buttons (sword, sub-weapon,
  items, pause, escape) onto the 640x400 game surface and maps finger touches
  onto SDL keyboard events.

  How it works:
    - SDL2 runs underneath sdl12-compat. Finger events (SDL_FINGERDOWN /
      FINGERMOTION / FINGERUP = 0x700/0x702/0x701) are SDL2 events that
      sdl12-compat does not translate and would silently drop.
    - Two independent capture paths feed one shared handler; both are harmless
      when active simultaneously (button press state is idempotent):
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

  Diagnostic mode (default ON, MOG_TOUCH_DIAG=0 disables): every active touch
  is drawn as a bright dot at its mapped surface coordinate (green = arrived
  via the SDL2 event watch, orange = arrived via the UIKit fallback), and a
  status line shows per-path event counters and the viewport geometry used
  for the mapping. If touches land offset from where fingers actually are,
  the mapping is wrong; if no dots appear at all, touch delivery is broken
  upstream.

  Buttons are translucent dark shapes with a light outline. The surface is
  8-bit palettized with no alpha channel, so translucency is faked by
  per-pixel blending against the current framebuffer through a precomputed
  256-entry palette LUT.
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
/* Button layout, in 640x400 surface coordinates */

enum { ARROW_NONE = 0, ARROW_UP, ARROW_DOWN, ARROW_LEFT, ARROW_RIGHT };
enum { SHAPE_CELLS = 0, SHAPE_CIRCLE, SHAPE_RRECT };

typedef struct {
    SDL_Rect hit;   /* hit area, generous; drawing uses the shape params */
    int shape;
    int scancode;   /* SDL2 scancode to inject */
    int sym;        /* SDL2 keycode to inject */
    const char *label;
    int arrow;
    int pressed;
} TouchButton;

/* D-pad geometry: one cross made of 5 cells on a 3x3 grid of CELL px,
   centered on (DPAD_CX, DPAD_CY). */
#define DPAD_CELL 48
#define DPAD_CX   110
#define DPAD_CY   320
#define DPAD_X0   (DPAD_CX - DPAD_CELL * 3 / 2)
#define DPAD_Y0   (DPAD_CY - DPAD_CELL * 3 / 2)

static TouchButton Buttons[] = {
    /* left D-pad arms (drawn as one cross, hit-tested per arm cell) */
    {{ DPAD_X0 + DPAD_CELL, DPAD_Y0,               DPAD_CELL, DPAD_CELL }, SHAPE_CELLS, MOG_SCAN_UP,     MOG_KC_UP,     "", ARROW_UP,    0},
    {{ DPAD_X0 + DPAD_CELL, DPAD_Y0 + DPAD_CELL*2, DPAD_CELL, DPAD_CELL }, SHAPE_CELLS, MOG_SCAN_DOWN,   MOG_KC_DOWN,   "", ARROW_DOWN,  0},
    {{ DPAD_X0,             DPAD_Y0 + DPAD_CELL,   DPAD_CELL, DPAD_CELL }, SHAPE_CELLS, MOG_SCAN_LEFT,   MOG_KC_LEFT,   "", ARROW_LEFT,  0},
    {{ DPAD_X0 + DPAD_CELL*2, DPAD_Y0 + DPAD_CELL, DPAD_CELL, DPAD_CELL }, SHAPE_CELLS, MOG_SCAN_RIGHT,  MOG_KC_RIGHT,  "", ARROW_RIGHT, 0},
    /* right action cluster: translucent circles */
    {{517, 292, 68, 68}, SHAPE_CIRCLE, MOG_SCAN_SPACE,  MOG_KC_SPACE,  "ATK", ARROW_NONE, 0},  /* sword / start */
    {{566, 212, 60, 60}, SHAPE_CIRCLE, MOG_SCAN_M,      MOG_KC_M,      "SUB", ARROW_NONE, 0},  /* sub-weapon    */
    {{498, 212, 60, 60}, SHAPE_CIRCLE, MOG_SCAN_F1,     MOG_KC_F1,     "ITM", ARROW_NONE, 0},  /* item screen   */
    /* top corners: rounded rects */
    {{564,  24, 64, 40}, SHAPE_RRECT,  MOG_SCAN_F2,     MOG_KC_F2,     "PSE", ARROW_NONE, 0},  /* pause         */
    {{ 12,  24, 64, 40}, SHAPE_RRECT,  MOG_SCAN_ESCAPE, MOG_KC_ESCAPE, "ESC", ARROW_NONE, 0},  /* back to title */
};
#define N_BUTTONS (sizeof(Buttons) / sizeof(Buttons[0]))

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
push_key(const TouchButton *btn, int down)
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
            TouchSlots[slot].x = x;
            TouchSlots[slot].y = y;
            TouchSlots[slot].source = source;
        }
        if (btn >= 0) {
            press_button(btn, 1);
        }
        break;

    case 1:
        slot = find_touch_slot(fingerId);
        if (slot < 0 || !map_point(xn, yn, &x, &y)) {
            break;
        }
        TouchSlots[slot].x = x;
        TouchSlots[slot].y = y;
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

static void
draw_arrow(const SDL_Rect *cell, int arrow, Uint8 v)
{
    int cx = cell->x + cell->w / 2;
    int cy = cell->y + cell->h / 2;
    int s = (cell->w < cell->h ? cell->w : cell->h) / 2 - 8;
    int dy, dx;
    switch (arrow) {
    case ARROW_UP:
        for (dy = 0; dy < s; dy++) {
            draw_rect(cx - dy, cy - s / 2 + dy, dy * 2 + 1, 1, v);
        }
        break;
    case ARROW_DOWN:
        for (dy = 0; dy < s; dy++) {
            draw_rect(cx - (s - 1 - dy), cy - s / 2 + dy, (s - 1 - dy) * 2 + 1, 1, v);
        }
        break;
    case ARROW_LEFT:
        for (dx = 0; dx < s; dx++) {
            draw_rect(cx - s / 2 + dx, cy - dx, 1, dx * 2 + 1, v);
        }
        break;
    case ARROW_RIGHT:
        for (dx = 0; dx < s; dx++) {
            draw_rect(cx - s / 2 + dx, cy - (s - 1 - dx), 1, (s - 1 - dx) * 2 + 1, v);
        }
        break;
    default:
        break;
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

/* signed distance to the D-pad cross; negative inside. Built as the union
   of a vertical bar and a horizontal bar: outer corners rounded, reentrant
   corners stay sharp, junctions seamless. */
static double
sd_cross(double px, double py)
{
    double cx = DPAD_CX, cy = DPAD_CY;
    double half = DPAD_CELL / 2.0;
    double len = DPAD_CELL * 1.5;
    double d_vert = sd_rbox(px, py, cx, cy, half, len, 10);
    double d_horz = sd_rbox(px, py, cx, cy, len, half, 10);
    return d_vert < d_horz ? d_vert : d_horz;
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

static double
sd_cross_cb(double px, double py, const void *ctx)
{
    (void)ctx;
    return sd_cross(px, py);
}

/* ------------------------------------------------------------------ */
/* overlay rendering */

static void
draw_dpad(void)
{
    int i, x1, y1;
    /* base cross: translucent dark fill with light outline */
    x1 = DPAD_X0 + DPAD_CELL * 3;
    y1 = DPAD_Y0 + DPAD_CELL * 3;
    draw_sd_shape(sd_cross_cb, NULL, DPAD_X0, DPAD_Y0, x1, y1,
                  LUTFill, ColBorderI);

    /* pressed arm: brighter translucent fill over that arm's cell region */
    for (i = 0; i < 4; i++) {
        if (Buttons[i].pressed) {
            int xx, yy;
            SDL_Rect *c = &Buttons[i].hit;
            for (yy = c->y; yy < c->y + c->h; yy++) {
                for (xx = c->x; xx < c->x + c->w; xx++) {
                    double d = sd_cross(xx + 0.5, yy + 0.5);
                    if (d >= -2.6 && d < 0) {
                        put_px(xx, yy, ColBorderPressI);
                    } else if (d < 0) {
                        blend_px(xx, yy, LUTPress);
                    }
                }
            }
        }
    }

    /* arrows: pressed arm gets the brighter glyph color */
    for (i = 0; i < 4; i++) {
        draw_arrow(&Buttons[i].hit, Buttons[i].arrow,
                   Buttons[i].pressed ? ColBorderPressI : ColGlyphI);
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
    }

    {
        const char *d = getenv("MOG_TOUCH_DIAG");
        DiagEnabled = (d != NULL && strcmp(d, "0") == 0) ? 0 : 1;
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

    draw_dpad();
    for (i = 4; i < (int)N_BUTTONS; i++) {
        draw_action_button(&Buttons[i]);
    }
    draw_debug(screen);

    DrawSurf = NULL;
    SDL_UnlockSurface(screen);
}
