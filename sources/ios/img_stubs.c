/*
  img_stubs.c - stubs for SDL_image loaders we do not ship on iOS.

  SDL_image 1.2's IMG.c references every loader unconditionally from its
  format table. The game only ever loads .pcx files (get_palette() in
  gameaux.cpp), so JPG/PNG/TIF/WEBP are stubbed out instead of pulling in
  libjpeg/libpng/etc. or the macOS-only IMG_ImageIO.m backend. If a JPG/PNG/
  TIF/WEBP file is somehow requested, IMG_Load() simply fails gracefully.
*/
#include "SDL_image.h"

#define IMG_STUB_LOADER(fmt)                                   \
int IMG_is##fmt(SDL_RWops *src)                                \
{                                                              \
    (void)src;                                                 \
    return 0;                                                  \
}                                                              \
SDL_Surface *IMG_Load##fmt##_RW(SDL_RWops *src)                \
{                                                              \
    (void)src;                                                 \
    SDL_SetError(#fmt " support is not compiled in");          \
    return NULL;                                               \
}                                                              \
int IMG_Init##fmt(void)                                        \
{                                                              \
    return 0;                                                  \
}                                                              \
void IMG_Quit##fmt(void)                                       \
{                                                              \
}

IMG_STUB_LOADER(JPG)
IMG_STUB_LOADER(PNG)
IMG_STUB_LOADER(TIF)
IMG_STUB_LOADER(WEBP)
