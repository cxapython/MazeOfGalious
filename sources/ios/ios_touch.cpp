/*
  ios_touch.cpp - on-screen touch controls for Maze of Galious on iOS.

  The game reads keyboard state through SDL_GetKeyState() (gamecycle.cpp) and
  reacts to keyboard events. On iOS there is no keyboard, so this overlay maps
  finger touches onto SDL keyboard events:
    - Four fixed direction buttons on the left can be pressed directly or
      selected by sliding between them.
    - The independent jump button can be held alongside a direction or attack.

  How it works:
    - SDL2 runs underneath sdl12-compat. Finger events (SDL_FINGERDOWN /
      FINGERMOTION / FINGERUP = 0x700/0x702/0x701) are SDL2 events that
      sdl12-compat does not translate and would silently drop.
    - Two independent capture paths feed one shared handler; a key stays down
      until the last touch holding that button leaves:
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
    - SDL2's renderer normalizes its touch coordinates to the logical surface.
      UIKit reports window points, mapped back onto the same logical surface
      with SDL2's renderer conversion.

  Diagnostic mode (default OFF, MOG_TOUCH_DIAG=1 enables): every active touch
  is drawn as a bright dot at its mapped surface coordinate (green = arrived
  via the SDL2 event watch, orange = arrived via the UIKit fallback), and a
  status line shows per-path event counters and the logical surface size.
  If touches land offset from where fingers actually are,
  the mapping is wrong; if no dots appear at all, touch delivery is broken
  upstream.

  UIKit normally paints the controls above the pixel-art canvas without
  intercepting touches. If the native overlay isn't ready, the SDL fallback
  uses a palette LUT to blend onto the 8-bit framebuffer.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dlfcn.h>
#include <atomic>
#include "SDL.h"
#include "ios_touch.h"
#include "ios_save.h"

extern int STATE;

static std::atomic<unsigned> PendingSaveActions{0};

void mog_ios_request_save_action(unsigned action)
{
    PendingSaveActions.fetch_or(action);
}

unsigned mog_ios_take_save_actions()
{
    return PendingSaveActions.exchange(0);
}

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
struct SDL_Window;
struct SDL_Renderer;
typedef SDL_Window *(SDLCALL *SDL12_GetWindowFn)(void);
typedef SDL_Renderer *(*SDL2_GetRendererFn)(SDL_Window *window);
typedef int (*SDL2_RenderSetIntegerScaleFn)(SDL_Renderer *renderer, SDL_bool enable);
typedef int (*SDL2_GetRendererOutputSizeFn)(SDL_Renderer *renderer, int *width, int *height);
typedef void (*SDL2_RenderWindowToLogicalFn)(SDL_Renderer *renderer, int x, int y, float *logical_x, float *logical_y);

/* SDL2 scancodes / keycodes for the keys we inject. The SDL2 values are
   required because sdl12-compat's SDL_GetKeyState is fed exclusively by SDL2
   keyboard events (its EventFilter20to12), so an SDL 1.2 SDL_KEYDOWN pushed
   into the 1.2 event queue would leave KeyState untouched and the game would
   never see the press. Injecting the SDL2 event makes the filter update
   KeyState synchronously during SDL2's SDL_PushEvent. */
enum {
    MOG_SCAN_UP    = 82,  MOG_SCAN_DOWN = 81, MOG_SCAN_LEFT = 80,
    MOG_SCAN_RIGHT = 79,  MOG_SCAN_SPACE = 44, MOG_SCAN_M = 16,
    MOG_SCAN_F1    = 58,
    MOG_SCAN_JUMP  = 104
};
enum {
    MOG_KC_UP    = 0x40000052, MOG_KC_DOWN = 0x40000051,
    MOG_KC_LEFT  = 0x40000050, MOG_KC_RIGHT = 0x4000004F,
    MOG_KC_SPACE = 32,         MOG_KC_M = 109,
    MOG_KC_F1    = 0x4000003A, MOG_KC_JUMP = 0x40000068
};

/* ------------------------------------------------------------------ */
enum { BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_ATTACK, BTN_JUMP, BTN_SUB, BTN_ITEM, BTN_SETTINGS,
       BTN_NEW, BTN_AUTO, BTN_LOAD, BTN_CODE };

typedef struct {
    SDL_Rect area;
    int scancode;   /* SDL2 scancode to inject */
    int sym;        /* SDL2 keycode to inject */
    const char *label;
    int touches;
    unsigned action;  /* latch a tap instead of holding down a key */
} TouchButton;

static TouchButton Buttons[] = {
    {{}, MOG_SCAN_UP,     MOG_KC_UP,     NULL,  0},
    {{}, MOG_SCAN_DOWN,   MOG_KC_DOWN,   NULL,  0},
    {{}, MOG_SCAN_LEFT,   MOG_KC_LEFT,   NULL,  0},
    {{}, MOG_SCAN_RIGHT,  MOG_KC_RIGHT,  NULL,  0},
    {{}, MOG_SCAN_SPACE,  MOG_KC_SPACE,  "ATK", 0},
    {{}, MOG_SCAN_JUMP,   MOG_KC_JUMP,   "JMP", 0},
    {{}, MOG_SCAN_M,      MOG_KC_M,      "SUB", 0},
    {{}, MOG_SCAN_F1,     MOG_KC_F1,     "ITM", 0},
    {{}, 0, 0, "SET", 0, MOG_OPEN_SETTINGS},
    {{}, 0, 0, "NEW",  0, MOG_NEW_GAME},
    {{}, 0, 0, "AUTO", 0, MOG_LOAD_AUTO},
    {{}, 0, 0, "LOAD", 0, MOG_OPEN_SAVE_LIST},
    {{}, 0, 0, "CODE", 0, MOG_PROMPT_CODE},
};
#define N_BUTTONS (sizeof(Buttons) / sizeof(Buttons[0]))

static int CanvasWidth, CanvasHeight;
static SDL_Rect DPad;

static void
place_button(int button, int x, int y, int width, int height)
{
    Buttons[button].area = {(Sint16)x, (Sint16)y, (Uint16)width, (Uint16)height};
}

static void
layout_buttons(int game_width, int inset)
{
    const int game_left = (CanvasWidth - game_width) / 2;
    const int direction_width = 65;
    const int jump_diameter = 100;
    const int safe_origin = SDL_max(0, inset + 6 - 9);
    const int left = SDL_max(game_left - direction_width, safe_origin);
    const int right = CanvasWidth - SDL_max(game_left - jump_diameter, safe_origin);
    DPad = {(Sint16)(left + 12), 190, 200, 200};
    place_button(BTN_UP, left + 77, 190, 70, 65);
    place_button(BTN_DOWN, left + 77, 325, 70, 65);
    place_button(BTN_LEFT, left + 12, 255, direction_width, 70);
    place_button(BTN_RIGHT, left + 147, 255, direction_width, 70);
    place_button(BTN_ATTACK, right - 195, 302, 90, 90);
    place_button(BTN_JUMP, right - jump_diameter - 9, 253, jump_diameter, jump_diameter);
    place_button(BTN_SUB, right - 100, 189, 75, 49);
    place_button(BTN_ITEM, right - 178, 189, 71, 49);
    place_button(BTN_SETTINGS, left + 12, 24, 66, 42);
    for (int i = 0; i < MOG_IOS_TITLE_BUTTON_COUNT; ++i) {
        place_button(BTN_NEW + i, mog_ios_title_button_left(CanvasWidth, i), 344,
                     MOG_IOS_TITLE_BUTTON_WIDTH, 36);
    }
}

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
    {0x1,0x1,0x1,0x5,0x2},
    {0x5,0x5,0x6,0x5,0x5},  /* K */
    {0x4,0x4,0x4,0x4,0x7},  /* L */
    {0x5,0x7,0x7,0x5,0x5},  /* M */
    {0x5,0x7,0x7,0x7,0x5},  /* N */
    {0x7,0x5,0x5,0x5,0x7},  /* O */
    {0x6,0x5,0x6,0x4,0x4},  /* P */
    {0x3,0x4,0x2,0x1,0x6},  /* S */
    {0x7,0x2,0x2,0x2,0x2},  /* T */
    {0x5,0x5,0x5,0x5,0x7},  /* U */
    {0x5,0x5,0x5,0x5,0x2},  /* V */
    {0x5,0x5,0x5,0x7,0x5},  /* W */
    {0x5,0x5,0x2,0x5,0x5},  /* X */
};
static const char FontChars[] = "0123456789:,ABCDEFGIJKLMNOPSTUVWX";
#define FONT_SCALE 2  /* each font pixel becomes a 2x2 block */

/* ------------------------------------------------------------------ */

static SDL2_AddEventWatchFn SDL2_AddEventWatch = NULL;
static SDL2_PushEventFn SDL2_PushEvent = NULL;
static SDL2_RenderWindowToLogicalFn SDL2_RenderWindowToLogical = NULL;
static SDL_Renderer *VideoRenderer = NULL;
static int TouchReady = 0;      /* SDL2 event API available */
static int OverlayReady = 0;    /* draw path usable even without SDL2 */
static int DiagEnabled = 1;

/* palette-derived colors (computed lazily in the draw pass) */
static Uint8 LUTFill[256], LUTPress[256], LUTJump[256], LUTJumpPress[256];
static Uint8 LUTEdge[256], LUTJumpEdge[256], LUTArrowEdge[256];
static Uint8 ColBorderPressI, ColGlyphI, ColJumpI;
static Uint8 ColDotSDL2I, ColDotUIKI, ColStatusI;
static SDL_Color OverlayPalette[256];
static int ColorsReady = 0;

static int CountSDL2 = 0, CountUIK = 0;

#define MAX_TOUCH_SLOTS 20
static struct {
    long long fingerId;
    int button;   /* -1 = not on a button */
    int x, y;     /* last mapped surface position (debug dot) */
    int source;   /* 0 = SDL2 event watch, 1 = UIKit fallback */
} TouchSlots[MAX_TOUCH_SLOTS];

/* ------------------------------------------------------------------ */
/* shared finger handling (SDL2 event watch + UIKit fallback) */

static double
sd_rbox(double x, double y, double center_x, double center_y, double half_width, double half_height, double radius)
{
    const double dx = fabs(x - center_x) - (half_width - radius);
    const double dy = fabs(y - center_y) - (half_height - radius);
    const double outside_x = SDL_max(dx, 0.0);
    const double outside_y = SDL_max(dy, 0.0);
    return sqrt(outside_x * outside_x + outside_y * outside_y) + SDL_min(SDL_max(dx, dy), 0.0) - radius;
}

static double
dpad_distance(double x, double y)
{
    const double center_x = DPad.x + DPad.w / 2.0;
    const double center_y = DPad.y + DPad.h / 2.0;
    const double horizontal = sd_rbox(x, y, center_x, center_y, DPad.w / 2.0, 35, 12);
    const double vertical = sd_rbox(x, y, center_x, center_y, 35, DPad.h / 2.0, 12);
    return SDL_min(horizontal, vertical);
}

static int
dpad_direction(double x, double y)
{
    const double dx = x - (DPad.x + DPad.w / 2.0);
    const double dy = y - (DPad.y + DPad.h / 2.0);
    if (fabs(dx) <= 14 && fabs(dy) <= 14) {
        return -1;
    }
    if (fabs(dx) > fabs(dy)) {
        return dx < 0 ? BTN_LEFT : BTN_RIGHT;
    }
    return dy < 0 ? BTN_UP : BTN_DOWN;
}

static bool
is_primary_action(int button)
{
    return button == BTN_ATTACK || button == BTN_JUMP;
}

static double
action_distance(int button, double x, double y)
{
    const SDL_Rect &area = Buttons[button].area;
    const double half_height = area.h / 2.0;
    const double radius = is_primary_action(button) ? half_height : 16.0;
    return sd_rbox(x, y, area.x + area.w / 2.0, area.y + half_height, area.w / 2.0, half_height, radius);
}

static bool
button_visible(int button)
{
    if (button >= BTN_NEW) return STATE == 2;
    if (button == BTN_SETTINGS) return STATE >= 4;
    return STATE != 2;
}

static int
hit_button(int x, int y)
{
    if (x < 0 || y < 0 || x >= CanvasWidth || y >= CanvasHeight) {
        return -1;
    }
    if (button_visible(BTN_UP) && dpad_distance(x, y) < 9) {
        return dpad_direction(x, y);
    }
    int hit = -1;
    double nearest = 8;
    for (int button = BTN_ATTACK; button < (int)N_BUTTONS; button++) {
        if (!button_visible(button)) continue;
        const double distance = action_distance(button, x, y);
        if (distance < nearest) {
            hit = button;
            nearest = distance;
        }
    }
    return hit;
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

static int
find_touch_slot(long long fingerId, int source)
{
    int i;
    for (i = 0; i < MAX_TOUCH_SLOTS; i++) {
        if (TouchSlots[i].fingerId == fingerId && TouchSlots[i].source == source) {
            return i;
        }
    }
    return -1;
}

static void
set_touch_button(int slot, int button, bool began = false)
{
    int previous = TouchSlots[slot].button;
    if (previous == button) {
        return;
    }
    TouchSlots[slot].button = button;
    if (previous >= 0) {
        TouchButton *released = &Buttons[previous];
        if (--released->touches == 0 && !released->action) {
            push_key_event(released->scancode, released->sym, 0);
        }
    }
    if (button >= 0) {
        TouchButton *pressed = &Buttons[button];
        if (pressed->touches++ == 0) {
            if (!pressed->action) push_key_event(pressed->scancode, pressed->sym, 1);
            else if (began) mog_ios_request_save_action(pressed->action);
        }
    }
}

void mog_ios_touch_release_all(void)
{
    for (int slot = 0; slot < MAX_TOUCH_SLOTS; ++slot) {
        set_touch_button(slot, -1);
        TouchSlots[slot].fingerId = -1;
        TouchSlots[slot].source = -1;
    }
}

/* phase: 0 = down, 1 = motion, 2 = up */
static void
handle_finger(int phase, int x, int y, long long fingerId, int source)
{
    int slot = find_touch_slot(fingerId, source);

    if (phase == 2) {
        if (slot >= 0) {
            set_touch_button(slot, -1);
            TouchSlots[slot].fingerId = -1;
            TouchSlots[slot].source = -1;
        }
        return;
    }
    if ((phase != 0 && phase != 1) || mog_ios_save_menu_visible()) {
        return;
    }
    if (slot < 0) {
        if (phase != 0 || (slot = find_touch_slot(-1, -1)) < 0) {
            return;
        }
        TouchSlots[slot].fingerId = fingerId;
        TouchSlots[slot].source = source;
    }
    TouchSlots[slot].x = x;
    TouchSlots[slot].y = y;
    // Sliding a finger while playing must not activate a save button.
    int button = hit_button(x, y);
    if (phase == 1 && button >= 0 && Buttons[button].action &&
        TouchSlots[slot].button != button) button = -1;
    set_touch_button(slot, button, phase == 0);
}

static int SDLCALL
FingerWatch(void *userdata, SDL2_Event *ev)
{
    (void)userdata;
    if (!TouchReady) {
        return 1;
    }

    int phase;
    switch (ev->type) {
    case SDL2_FINGERDOWN:
        phase = 0;
        break;
    case SDL2_FINGERMOTION:
        phase = 1;
        break;
    case SDL2_FINGERUP:
        phase = 2;
        break;
    default:
        return 1;
    }
    CountSDL2++;
    handle_finger(phase, (int)floor(ev->tfinger.x * CanvasWidth),
                  (int)floor(ev->tfinger.y * CanvasHeight), ev->tfinger.fingerId, 0);
    return 1;  /* keep the event for anyone else */
}

/* UIKit fallback entry point (called from ios_shim.mm's gesture recognizer).
   phase: 0=began, 1=moved, 2=ended, 3=cancelled. */
void
mog_ios_uikit_touch_cb(int phase, int x, int y, long long fingerId)
{
    if (TouchReady && VideoRenderer && SDL2_RenderWindowToLogical) {
        float logical_x, logical_y;
        SDL2_RenderWindowToLogical(VideoRenderer, x, y, &logical_x, &logical_y);
        CountUIK++;
        handle_finger(phase == 3 ? 2 : phase, (int)floor(logical_x), (int)floor(logical_y), fingerId, 1);
    }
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
draw_glyph(int x, int y, int ch, Uint8 v, int scale)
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
                draw_rect(x + (2 - b) * scale, y + r * scale, scale, scale, v);
            }
        }
    }
}

static void
draw_label(const SDL_Rect *area, const char *label, Uint8 v, int scale)
{
    int len = (int)strlen(label);
    int w = (len * 4 - 1) * scale;
    int h = 5 * scale;
    int x = area->x + (area->w - w) / 2;
    int y = area->y + (area->h - h) / 2;
    int i;
    for (i = 0; i < len; i++) {
        draw_glyph(x + i * 4 * scale, y, label[i], v, scale);
    }
}

static void
draw_text(int x, int y, const char *text, Uint8 v)
{
    int i;
    for (i = 0; text[i]; i++) {
        draw_glyph(x + i * 4 * FONT_SCALE, y, text[i], v, FONT_SCALE);
    }
}

static void
draw_action(int button)
{
    const TouchButton &control = Buttons[button];
    const SDL_Rect &area = control.area;
    const bool jump = button == BTN_JUMP;
    const Uint8 *fill = jump ? (control.touches ? LUTJumpPress : LUTJump)
                            : (control.touches ? LUTPress : LUTFill);
    const Uint8 *edge = jump ? LUTJumpEdge : LUTEdge;
    const Uint8 highlight = jump ? ColJumpI : ColBorderPressI;
    for (int row = area.y; row < area.y + area.h; row++) {
        for (int col = area.x; col < area.x + area.w; col++) {
            const double distance = action_distance(button, col + 0.5, row + 0.5);
            if (distance < 0.0) {
                if (control.touches && distance >= -1.6) {
                    put_px(col, row, highlight);
                } else {
                    blend_px(col, row, distance >= -1.6 ? edge : fill);
                }
            }
        }
    }
    const Uint8 glyph = jump ? ColJumpI : (control.touches ? ColBorderPressI : ColGlyphI);
    draw_label(&area, control.label, glyph, is_primary_action(button) ? 4 : FONT_SCALE);
}

static double
segment_distance(double x, double y, double start_x, double start_y,
                 double end_x, double end_y)
{
    const double delta_x = end_x - start_x;
    const double delta_y = end_y - start_y;
    const double projection = ((x - start_x) * delta_x + (y - start_y) * delta_y) /
                              (delta_x * delta_x + delta_y * delta_y);
    const double along = fmin(1.0, fmax(0.0, projection));
    return hypot(x - start_x - along * delta_x, y - start_y - along * delta_y);
}

static void
draw_arrow(const TouchButton *btn)
{
    static const int axes[][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
    };
    const SDL_Rect &area = btn->area;
    const double center_x = area.x + area.w / 2.0;
    const double center_y = area.y + area.h / 2.0;
    const int *axis = axes[btn->scancode - MOG_SCAN_RIGHT];
    const Uint8 arrow = btn->touches ? ColBorderPressI : ColGlyphI;

    for (int row = (int)center_y - 16; row < center_y + 16; row++) {
        for (int col = (int)center_x - 16; col < center_x + 16; col++) {
            const double offset_x = col + 0.5 - center_x;
            const double offset_y = row + 0.5 - center_y;
            const double along = offset_x * axis[0] + offset_y * axis[1];
            const double across = fabs(offset_y * axis[0] - offset_x * axis[1]);
            const double shaft = hypot(across, along - fmin(10.0, fmax(-12.0, along)));
            const double tip = segment_distance(along, across, 1.0, 9.0, 10.0, 0.0);
            const double distance = fmin(shaft, tip);
            if (distance < 1.9) {
                put_px(col, row, arrow);
            } else if (distance < 2.7) {
                blend_px(col, row, LUTArrowEdge);
            }
        }
    }
}

static void
draw_dpad()
{
    for (int row = DPad.y; row < DPad.y + DPad.h; row++) {
        for (int col = DPad.x; col < DPad.x + DPad.w; col++) {
            const double distance = dpad_distance(col + 0.5, row + 0.5);
            if (distance < 0.0) {
                const int direction = dpad_direction(col + 0.5, row + 0.5);
                const bool pressed = direction >= 0 && Buttons[direction].touches;
                if (pressed && distance >= -1.6) {
                    put_px(col, row, ColBorderPressI);
                } else {
                    blend_px(col, row, distance >= -1.6 ? LUTEdge : (pressed ? LUTPress : LUTFill));
                }
            }
        }
    }
    for (int direction = BTN_UP; direction <= BTN_RIGHT; direction++) {
        draw_arrow(&Buttons[direction]);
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
        if (TouchSlots[i].source != -1) {
            draw_rect(TouchSlots[i].x - 3, TouchSlots[i].y - 3, 7, 7,
                      TouchSlots[i].source == 0 ? ColDotSDL2I : ColDotUIKI);
        }
    }

    /* status line: per-path counters + geometry actually used for mapping */
    snprintf(status, sizeof(status), "S%d U%d %dX%d", CountSDL2, CountUIK, screen->w, screen->h);
    w = (int)strlen(status) * 4 * FONT_SCALE - FONT_SCALE;
    x = (screen->w - w) / 2;
    draw_text(x, 4, status, ColStatusI);
}

/* ------------------------------------------------------------------ */

SDL_Surface *
mog_ios_video_mode(int game_width, int game_height, int depth, unsigned int flags)
{
    SDL_Surface *surface = SDL_SetVideoMode(game_width, game_height, depth, flags);
    if (surface == NULL) {
        return NULL;
    }

    int inset = 0;
    void *sdl2 = dlopen("@executable_path/libSDL2-2.0.0.dylib", RTLD_NOW);
    if (sdl2 != NULL) {
        SDL12_GetWindowFn get_window = (SDL12_GetWindowFn)SDL_GL_GetProcAddress("SDL12COMPAT_GetWindow");
        SDL2_GetRendererFn get_renderer = (SDL2_GetRendererFn)dlsym(sdl2, "SDL_GetRenderer");
        SDL2_GetRendererOutputSizeFn get_size = (SDL2_GetRendererOutputSizeFn)dlsym(sdl2, "SDL_GetRendererOutputSize");
        SDL2_RenderSetIntegerScaleFn set_scale = (SDL2_RenderSetIntegerScaleFn)dlsym(sdl2, "SDL_RenderSetIntegerScale");
        SDL2_RenderWindowToLogical = (SDL2_RenderWindowToLogicalFn)dlsym(sdl2, "SDL_RenderWindowToLogical");
        SDL_Window *window = get_window ? get_window() : NULL;
        VideoRenderer = window && get_renderer ? get_renderer(window) : NULL;
        int output_width, output_height;
        if (VideoRenderer && get_size && set_scale && get_size(VideoRenderer, &output_width, &output_height) == 0) {
            const int scale = SDL_min(output_width / game_width, output_height / game_height);
            if (scale > 0) {
                const int gutter = (output_width / scale - game_width) / 2;
                if (gutter > 0) {
                    surface = SDL_SetVideoMode(game_width + 2 * gutter, game_height, depth, flags);
                    if (surface == NULL) {
                        surface = SDL_SetVideoMode(game_width, game_height, depth, flags);
                    }
                    window = get_window();
                    VideoRenderer = window ? get_renderer(window) : NULL;
                }
            }
            if (VideoRenderer) {
                set_scale(VideoRenderer, scale > 0 ? SDL_TRUE : SDL_FALSE);
            }
        }
        if (VideoRenderer && SDL2_RenderWindowToLogical) {
            float edge_x, safe_x, logical_y;
            SDL2_RenderWindowToLogical(VideoRenderer, 0, 0, &edge_x, &logical_y);
            SDL2_RenderWindowToLogical(VideoRenderer, mog_ios_horizontal_safe_inset(), 0, &safe_x, &logical_y);
            inset = (int)ceil(safe_x - edge_x);
        }
        dlclose(sdl2);
    }
    if (surface) {
        CanvasWidth = surface->w;
        CanvasHeight = surface->h;
        layout_buttons(game_width, inset);
    }
    return surface;
}

void
mog_ios_touch_init(void)
{
    void *sdl2;
    int i;

    for (i = 0; i < MAX_TOUCH_SLOTS; i++) {
        TouchSlots[i].fingerId = -1;
        TouchSlots[i].button = -1;
        TouchSlots[i].source = -1;
    }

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

int
mog_ios_canvas_mapping(MogIosCanvasMapping *mapping)
{
    if (!VideoRenderer || !SDL2_RenderWindowToLogical) return false;

    // Invert the exact same renderer mapping used by UIKit touch input,
    // including its drawable scale and any letterboxing.
    constexpr int span = 256;
    float x0, y0, x1, y1;
    SDL2_RenderWindowToLogical(VideoRenderer, 0, 0, &x0, &y0);
    SDL2_RenderWindowToLogical(VideoRenderer, span, span, &x1, &y1);
    if (!(x1 > x0 && y1 > y0)) return false;
    *mapping = {x0, y0, span / (x1 - x0), span / (y1 - y0)};
    return 1;
}

static bool
update_native_controls()
{
    MogIosCanvasMapping m;
    if (!mog_ios_canvas_mapping(&m)) return false;
    static const char *const symbols[N_BUTTONS] = {
        "chevron.up", "chevron.down", "chevron.left", "chevron.right",
        nullptr, nullptr, nullptr, nullptr, "gearshape", "plus", "arrow.clockwise", "folder", "key"
    };
    MogIosControlVisual controls[N_BUTTONS];
    for (int i = 0; i < (int)N_BUTTONS; i++) {
        const TouchButton &button = Buttons[i];
        const SDL_Rect &area = button.area;
        const bool direction = i <= BTN_RIGHT;
        const float inset = direction ? 3.0f : 0.0f;
        controls[i] = {(area.x + inset - m.x0) * m.sx, (area.y + inset - m.y0) * m.sy,
                       (area.w - 2 * inset) * m.sx, (area.h - 2 * inset) * m.sy,
                       i == BTN_SETTINGS ? nullptr : button.label, symbols[i], direction ? MOG_CONTROL_DIRECTION :
                           (is_primary_action(i) ? MOG_CONTROL_ACTION : MOG_CONTROL_PILL),
                       button_visible(i), button.touches > 0};
    }
    return mog_ios_uikit_draw_controls(controls, N_BUTTONS) != 0;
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

    const bool native = update_native_controls();
    if (native && !DiagEnabled) return;

    const SDL_Palette *palette = screen->format->palette;
    if (!ColorsReady || memcmp(OverlayPalette, palette->colors, sizeof(OverlayPalette)) != 0) {
        memcpy(OverlayPalette, palette->colors, sizeof(OverlayPalette));
        build_lut(screen, LUTFill, 37, 52, 70, 0);
        build_lut(screen, LUTPress, 84, 145, 210, 26);
        build_lut(screen, LUTJump, 123, 85, 31, 0);
        build_lut(screen, LUTJumpPress, 225, 151, 56, 26);
        build_lut(screen, LUTEdge, 157, 182, 207, 96);
        build_lut(screen, LUTJumpEdge, 229, 176, 89, 112);
        build_lut(screen, LUTArrowEdge, 230, 230, 235, 120);
        ColBorderPressI = (Uint8)SDL_MapRGB(screen->format, 255, 255, 255);
        ColGlyphI = (Uint8)SDL_MapRGB(screen->format, 230, 230, 235);
        ColJumpI = (Uint8)SDL_MapRGB(screen->format, 255, 213, 137);
        ColDotSDL2I = (Uint8)SDL_MapRGB(screen->format, 60, 255, 120);
        ColDotUIKI = (Uint8)SDL_MapRGB(screen->format, 255, 170, 40);
        ColStatusI = (Uint8)SDL_MapRGB(screen->format, 255, 225, 120);
        ColorsReady = 1;
    }

    if (SDL_LockSurface(screen) < 0) {
        return;
    }
    DrawSurf = screen;

    if (!native) {
        if (button_visible(BTN_UP)) draw_dpad();
        for (i = BTN_ATTACK; i < (int)N_BUTTONS; i++) {
            if (button_visible(i)) draw_action(i);
        }
    }
    draw_debug(screen);

    DrawSurf = NULL;
    SDL_UnlockSurface(screen);
}
