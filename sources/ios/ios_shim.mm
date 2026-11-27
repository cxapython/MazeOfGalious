/*
  ios_shim.mm - iOS early initialization for Maze of Galious.

  Sets the environment variables the rest of the port relies on and moves the
  working directory to the app bundle root so the game's relative asset paths
  ("graphics/...", "rooms/...", "sound/...") resolve on iOS.

  Env vars:
    SDL12_INTEGER_SCALE=1        - our patched sdl12-compat picks an integer
                                   scale factor and centers the viewport.
    SDL12COMPAT_SCALE_METHOD=nearest - nearest-neighbour (pixel-perfect) video
                                   output.
    SDL_TOUCH_MOUSE_EVENTS=0     - SDL2 hint: do not synthesize mouse events
                                   from finger touches.
    SDL_MOUSE_TOUCH_EVENTS=0     - SDL2 hint: do not synthesize touch events
                                   from mouse.
*/
#import <Foundation/Foundation.h>
#include <stdlib.h>
#include <unistd.h>
#include "ios_touch.h"

void
mog_ios_early_init(void)
{
    setenv("SDL12_INTEGER_SCALE", "1", 0);
    setenv("SDL12COMPAT_SCALE_METHOD", "nearest", 0);
    setenv("SDL_TOUCH_MOUSE_EVENTS", "0", 0);
    setenv("SDL_MOUSE_TOUCH_EVENTS", "0", 0);

    NSString *res = [[NSBundle mainBundle] resourcePath];
    if (res != nil) {
        chdir([res fileSystemRepresentation]);
    }
}
