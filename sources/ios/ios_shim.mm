/*
  ios_shim.mm - iOS early initialization and UIKit touch bridge for Maze of
  Galious.

  Sets the environment variables the rest of the port relies on and moves the
  working directory to the app bundle root so the game's relative asset paths
  ("graphics/...", "rooms/...", "sound/...") resolve on iOS.

  Additionally provides the touch overlay with:

    - mog_ios_get_metrics(): the integer-scale viewport geometry computed from
      UIScreen (rotation-aware window points + native pixels), so the overlay
      does not depend on the MOG_TOUCH_* env vars that the patched sdl12-compat
      exports. Window points come from UIScreen.bounds, drawable pixels from
      UIScreen.nativeBounds; the SDL window is full-screen, so window-normalized
      touch coordinates map linearly onto both.

    - mog_ios_uikit_touch_install(): a fallback touch capture path. A custom
      UIGestureRecognizer subclass on SDL's view reports raw touches to the
      overlay without consuming them (cancelsTouchesInView=NO, never leaves
      the Possible state), for environments (LiveContainer) where UIKit touch
      delivery to SDL2's own view handling diverges from the simulator.

  Env vars:
    SDL12COMPAT_HIGHDPI=1         - use native drawable pixels for scaling.
    SDL12COMPAT_SCALE_METHOD=nearest - nearest-neighbour (pixel-perfect) video
                                   output.
    SDL_TOUCH_MOUSE_EVENTS=0     - SDL2 hint: do not synthesize mouse events
                                   from finger touches.
    SDL_MOUSE_TOUCH_EVENTS=0     - SDL2 hint: do not synthesize touch events
                                   from mouse.
*/
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "ios_touch.h"

extern "C" void SDL12COMPAT_NSLog(const char *prefix, const char *text)
{
    fprintf(stderr, "%s%s\n", prefix ? prefix : "", text);
}

extern "C" void error_dialog(const char *message)
{
    SDL12COMPAT_NSLog(NULL, message);
}

void
mog_ios_early_init(void)
{
    setenv("SDL12COMPAT_HIGHDPI", "1", 0);
    setenv("SDL12COMPAT_SCALE_METHOD", "nearest", 0);
    setenv("SDL_TOUCH_MOUSE_EVENTS", "0", 0);
    setenv("SDL_MOUSE_TOUCH_EVENTS", "0", 0);

    NSString *res = [[NSBundle mainBundle] resourcePath];
    if (res != nil) {
        chdir([res fileSystemRepresentation]);
    }
}

/* ------------------------------------------------------------------ */
/* viewport metrics from UIScreen */

void
mog_ios_get_metrics(MOGTouchMetrics *m)
{
    m->winW = 0;
    m->winH = 0;
    m->vpX = 0;
    m->vpY = 0;
    m->scalePts = 0;
    m->ok = 0;

    @autoreleasepool {
        UIScreen *screen = [UIScreen mainScreen];
        CGSize pts = screen.bounds.size;         /* points, oriented */
        CGSize px = screen.nativeBounds.size;    /* pixels, physical */
        double winW = pts.width;
        double winH = pts.height;
        double outW = px.width;
        double outH = px.height;
        int k;
        double ptsPerPx;

        /* UIScreen.bounds is oriented with the interface (matches the SDL
           window), but nativeBounds is fixed to the physical screen and does
           NOT rotate. Align the axes before mixing the two, otherwise a
           portrait device running a landscape window produces a garbage
           points-per-pixel ratio (observed: 205,805 instead of 117,1). */
        if ((winW > winH) != (outW > outH)) {
            double tmp = outW;
            outW = outH;
            outH = tmp;
        }

        if (winW <= 0 || winH <= 0 || outW <= 0 || outH <= 0) {
            return;
        }

        /* integer scale k, same math SDL2's UpdateLogicalSize uses for a
           640x400 logical size (SDL_render.c) */
        if ((double)640 / (double)400 > outW / outH) {
            k = (int)(outW / 640);
        } else {
            k = (int)(outH / 400);
        }
        if (k < 1) {
            k = 1;
        }

        ptsPerPx = winW / outW;
        m->winW = winW;
        m->winH = winH;
        m->vpX = ((outW - 640 * k) / 2.0) * ptsPerPx;
        m->vpY = ((outH - 400 * k) / 2.0) * ptsPerPx;
        m->scalePts = k * ptsPerPx;
        m->ok = 1;
    }
}

/* ------------------------------------------------------------------ */
/* UIKit fallback touch observer */

/* A gesture recognizer that reports raw touches but never recognizes, so it
   never steals them from SDL's own view handling. */
@interface MOGTouchObserver : UIGestureRecognizer
@end

@implementation MOGTouchObserver

- (void)report:(NSSet<UITouch *> *)touches phase:(int)phase
{
    UIView *view = self.view;
    if (view == nil) {
        return;
    }
    CGSize b = view.bounds.size;
    if (b.width <= 0 || b.height <= 0) {
        return;
    }
    for (UITouch *t in touches) {
        CGPoint p = [t locationInView:view];
        mog_ios_uikit_touch_cb(phase, p.x / b.width, p.y / b.height,
                               (long long)(uintptr_t)t);
    }
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:0];
    [super touchesBegan:touches withEvent:event];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:1];
    [super touchesMoved:touches withEvent:event];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:2];
    [super touchesEnded:touches withEvent:event];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:3];
    [super touchesCancelled:touches withEvent:event];
}

@end

static int UIKitObserverInstalled = 0;

void
mog_ios_uikit_touch_install(void)
{
    if (UIKitObserverInstalled) {
        return;
    }

    @autoreleasepool {
        UIApplication *app = [UIApplication sharedApplication];
        Class sdlViewClass = NSClassFromString(@"SDL_uikitview");
        UIView *target = nil;

        /* prefer the SDL window's view */
        for (UIWindow *win in app.windows) {
            UIViewController *vc = win.rootViewController;
            if (vc != nil &&
                sdlViewClass != nil &&
                [vc.view isKindOfClass:sdlViewClass]) {
                target = vc.view;
                break;
            }
        }
        /* fall back to the first window's root view */
        if (target == nil && app.windows.count > 0) {
            UIViewController *vc = app.windows.firstObject.rootViewController;
            if (vc != nil) {
                target = vc.view;
            }
        }
        if (target == nil) {
            return;  /* retried on the next draw call */
        }

        MOGTouchObserver *obs =
            [[MOGTouchObserver alloc] initWithTarget:nil action:nil];
        obs.cancelsTouchesInView = NO;
        obs.delaysTouchesBegan = NO;
        obs.delaysTouchesEnded = NO;
        [target addGestureRecognizer:obs];
        /* intentionally not released: the view retains it and it must live
           for the whole app session (also keeps this ARC-safe) */

        UIKitObserverInstalled = 1;
        NSLog(@"ios_touch: UIKit fallback touch observer installed");
    }
}
