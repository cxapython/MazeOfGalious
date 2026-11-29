#ifndef MOG_SDL12_OPENGL_H
#define MOG_SDL12_OPENGL_H

#include "SDL_platform.h"

#ifdef __IPHONEOS__
#pragma push_macro("__IPHONEOS__")
#undef __IPHONEOS__
#include "SDL_opengl.h"
#pragma pop_macro("__IPHONEOS__")
#endif

#endif
