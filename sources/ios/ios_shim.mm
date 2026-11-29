/*
  ios_shim.mm - iOS early initialization and UIKit touch bridge for Maze of
  Galious.

  Sets the environment variables the rest of the port relies on and moves the
  working directory to the app bundle root so the game's relative asset paths
  ("graphics/...", "rooms/...", "sound/...") resolve on iOS.

  Additionally provides the touch overlay with:

    - mog_ios_horizontal_safe_inset(): the larger horizontal safe-area inset
      so both control groups clear the device cutout in either orientation.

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
#include <math.h>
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

static UIView *
touch_view(void)
{
    UIApplication *app = [UIApplication sharedApplication];
    Class sdlViewClass = NSClassFromString(@"SDL_uikitview");
    for (UIWindow *window in app.windows) {
        UIView *view = window.rootViewController.view;
        if ([view isKindOfClass:sdlViewClass]) {
            return view;
        }
    }
    return app.windows.firstObject.rootViewController.view;
}

int
mog_ios_horizontal_safe_inset(void)
{
    @autoreleasepool {
        UIView *view = touch_view();
        if (view == nil) {
            return 0;
        }
        UIEdgeInsets insets = view.safeAreaInsets;
        return (int)ceil(fmax(insets.left, insets.right));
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
    for (UITouch *touch in touches) {
        CGPoint point = [touch locationInView:view];
        mog_ios_uikit_touch_cb(phase, (int)floor(point.x), (int)floor(point.y),
                               (long long)(uintptr_t)touch);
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
        UIView *target = touch_view();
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
