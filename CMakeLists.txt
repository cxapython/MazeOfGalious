cmake_minimum_required(VERSION 3.21)
project(MazeOfGalious)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)

set(MOG_VERSION "0.63")

option(MOG_IOS "Build an iOS app bundle (device or simulator arm64)" OFF)
set(MOG_IOS_SDK "device" CACHE STRING "deps prefix under deps-ios/ios to link against: device|sim")

set(SHARED_SOURCES
	sources/MOGtypes.h
	sources/bitmaps.cpp
	sources/bitmaps.h
	sources/debug.cpp
	sources/debug.h
	sources/debug-report.cpp
	sources/demons.cpp
	sources/drawing.cpp
	sources/drawing.h
	sources/filehandling.cpp
	sources/filehandling.h
	sources/gameaux.cpp
	sources/gamecycle.cpp
	sources/gameinteractions.cpp
	sources/gameobjects.cpp
	sources/gametiles.cpp
	sources/ingamecycle.cpp
	sources/keyboard.cpp
	sources/line_clip.cpp
	sources/line_clip.h
	sources/loadpcx.cpp
	sources/loadpcx.h
	sources/main.cpp
	sources/mog.h
	sources/object.h
	sources/passwords.cpp
	sources/path.cpp
	sources/render.cpp
	sources/resource.h
	sources/roomchange.cpp
	sources/shrines.cpp
	sources/sound.cpp
	sources/sound.h
	sources/sprites.h
	sources/tiles.h
)

set(MAC_SOURCES
	"build/osx/Maze of Galious/SDLMain.h"
	"build/osx/Maze of Galious/SDLMain.m"
)

set(SHARED_LIBS
)

if (NOT MOG_IOS)
find_package(SDL REQUIRED)
find_package(SDL_image REQUIRED)
find_package(SDL_mixer REQUIRED)
find_package(SDL_sound REQUIRED)
endif()

include_directories(.)

if (SDL_FOUND)
	include_directories(${SDL_INCLUDE_DIRS} ${SDL_INCLUDE_DIR})
	set(SHARED_SOURCES ${SHARED_SOURCES} ${SDL_SOURCES})
	set(SHARED_LIBS ${SHARED_LIBS} ${SDL_LIBRARIES})
endif()

if (SDL_IMAGE_FOUND)
	include_directories(${SDL_IMAGE_INCLUDE_DIRS})
	set(SHARED_SOURCES ${SHARED_SOURCES} ${SDL_IMAGE_SOURCES})
	set(SHARED_LIBS ${SHARED_LIBS} ${SDL_IMAGE_LIBRARIES})
endif()

if (SDL_MIXER_FOUND)
	include_directories(${SDL_MIXER_INCLUDE_DIRS})
	set(SHARED_SOURCES ${SHARED_SOURCES} ${SDL_MIXER_SOURCES})
	set(SHARED_LIBS ${SHARED_LIBS} ${SDL_MIXER_LIBRARIES})
endif()

if (SDL_SOUND_FOUND)
	include_directories(${SDL_SOUND_INCLUDE_DIR})
	set(SHARED_SOURCES ${SHARED_SOURCES} ${SDL_SOUND_SOURCES})
	set(SHARED_LIBS ${SHARED_LIBS} ${SDL_SOUND_LIBRARIES})
endif()

if (MOG_IOS)
	enable_language(OBJCXX)
	set(MOG_IOS_DEPS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../deps-ios" CACHE PATH "iOS dependencies root")
	set(IOS_DEPS "${MOG_IOS_DEPS_ROOT}/ios/${MOG_IOS_SDK}")
	set(IOS_SRC  "${MOG_IOS_DEPS_ROOT}/src")

	set(IOS_SOURCES
		sources/ios/ios_touch.h
		sources/ios/ios_code.h
		sources/ios/ios_text.h
		sources/ios/ios_save.h
		sources/ios/ios_preferences.h
		sources/ios/ios_save.mm
		sources/ios/ios_shim.mm
		sources/ios/ios_touch.cpp
		sources/ios/img_stubs.c
		# SDL_image 1.2: pure loaders only; JPG/PNG/TIF/WEBP are stubbed by
		# sources/ios/img_stubs.c (IMG.c's loader table references them
		# unconditionally). The game itself only loads PCX.
		${IOS_SRC}/SDL_image/IMG.c
		${IOS_SRC}/SDL_image/IMG_bmp.c
		${IOS_SRC}/SDL_image/IMG_gif.c
		${IOS_SRC}/SDL_image/IMG_lbm.c
		${IOS_SRC}/SDL_image/IMG_pcx.c
		${IOS_SRC}/SDL_image/IMG_pnm.c
		${IOS_SRC}/SDL_image/IMG_tga.c
		${IOS_SRC}/SDL_image/IMG_xcf.c
		${IOS_SRC}/SDL_image/IMG_xpm.c
		${IOS_SRC}/SDL_image/IMG_xv.c
		${IOS_SRC}/SDL_image/IMG_xxx.c
		# SDL_mixer 1.2: music is SDL_sound PCM streamed through Mix_HookMusic;
		# sfx are WAV, but a few (e.g. worldkey) ship as OGG only, so the OGG
		# loader is compiled in (direct binding to the static libvorbisfile,
		# no OGG_DYNAMIC dlopen).
		${IOS_SRC}/SDL_mixer/mixer.c
		${IOS_SRC}/SDL_mixer/music.c
		${IOS_SRC}/SDL_mixer/effects_internal.c
		${IOS_SRC}/SDL_mixer/effect_position.c
		${IOS_SRC}/SDL_mixer/effect_stereoreverse.c
		${IOS_SRC}/SDL_mixer/load_aiff.c
		${IOS_SRC}/SDL_mixer/load_voc.c
		${IOS_SRC}/SDL_mixer/dynamic_ogg.c
		${IOS_SRC}/SDL_mixer/load_ogg.c
		${IOS_SRC}/SDL_mixer/music_ogg.c
		# SDL_sound stable-1.0 (same source the macOS build uses via Homebrew):
		# WAV + OGG(vorbisfile) decoders only.
		${IOS_SRC}/SDL_sound/SDL_sound.c
		${IOS_SRC}/SDL_sound/audio_convert.c
		${IOS_SRC}/SDL_sound/alt_audio_convert.c
		${IOS_SRC}/SDL_sound/decoders/wav.c
		${IOS_SRC}/SDL_sound/decoders/ogg.c
	)

	set(IOS_ICONS
		build/ios/icons/AppIcon60x60@2x.png
		build/ios/icons/AppIcon60x60@3x.png
		build/ios/icons/AppIcon76x76@2x~ipad.png
		build/ios/icons/AppIcon83_5x83_5@2x~ipad.png
	)
	set_source_files_properties(${IOS_ICONS} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
	add_executable(MazeOfGalious MACOSX_BUNDLE ${SHARED_SOURCES} ${IOS_SOURCES} ${IOS_ICONS})

	# sdl12-compat compiled straight in as its own object library: it must see
	# SDL2 headers for "SDL.h"/"SDL_syswm.h" (its own include/SDL/*.h is only
	# for the game), while the game sources need the SDL 1.2 headers. Upstream
	# CMake only supports a static build of sdl12-compat on Linux; at runtime
	# it dlopens the bundled SDL2 dylib.
	add_library(mog_ios_sdl12compat OBJECT ${IOS_SRC}/sdl12-compat/src/SDL12_compat.c)
	target_compile_definitions(mog_ios_sdl12compat PRIVATE _THREAD_SAFE)
	target_compile_options(mog_ios_sdl12compat PRIVATE
		-include "${CMAKE_CURRENT_SOURCE_DIR}/build/ios/sdl12-opengl.h"
	)
	target_include_directories(mog_ios_sdl12compat PRIVATE
		${IOS_SRC}/sdl12-compat/src		# SDL20_syms.h
		${IOS_DEPS}/include/SDL2			# SDL2 headers (SDL.h, SDL_opengles2.h)
	)
	target_sources(MazeOfGalious PRIVATE $<TARGET_OBJECTS:mog_ios_sdl12compat>)

	# SDL2main.a provides real main() -> SDL_UIKitRunApp(); the game's main()
	# must therefore be renamed SDL_main.
	set_source_files_properties(sources/ios/ios_save.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
	set_source_files_properties(sources/main.cpp PROPERTIES
		COMPILE_DEFINITIONS "main=SDL_main")

	target_compile_definitions(MazeOfGalious PRIVATE
		MOG_IOS
		_THREAD_SAFE
		SOUND_SUPPORTS_WAV
		SOUND_SUPPORTS_OGG
		# SDL_mixer OGG support (direct static binding, see source list above)
		OGG_MUSIC
		# SDL_image on Apple defaults to the ImageIO/UIKit backend and compiles
		# every portable loader out (IMG.c's IMG_Load included). We vendored the
		# portable loaders only, so force the common C backend.
		SDL_IMAGE_USE_COMMON_BACKEND
		LOAD_BMP
		LOAD_GIF
		LOAD_LBM
		LOAD_PCX
		LOAD_PNM
		LOAD_XCF
		LOAD_XPM
		LOAD_XV
		LOAD_XXX
	)

	target_include_directories(MazeOfGalious PRIVATE
		${IOS_SRC}/sdl12-compat/include/SDL	# SDL 1.2 headers (SDL.h etc.)
		${IOS_SRC}/sdl12-compat/src		# SDL20_syms.h
		${IOS_DEPS}/include				# SDL2/ (SDL_opengles2.h), ogg/, vorbis/
		${IOS_SRC}/SDL_image
		${IOS_SRC}/SDL_mixer
		${IOS_SRC}/SDL_sound
	)

	target_link_libraries(MazeOfGalious
		${IOS_DEPS}/lib/libSDL2main.a
		${IOS_DEPS}/lib/libSDL2-2.0.0.dylib
		${IOS_DEPS}/lib/libvorbisfile.a
		${IOS_DEPS}/lib/libvorbis.a
		${IOS_DEPS}/lib/libogg.a
		"-framework Foundation"
		"-framework UIKit"
		"-framework CoreGraphics"
		"-framework QuartzCore"
		"-framework GameController"
	)

	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_BUNDLE_NAME "Maze of Galious")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_EXECUTABLE_NAME "Maze of Galious")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/build/ios/Info.plist.in")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER "com.braingames.MazeofGalious.ios")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_SHORT_VERSION_STRING "${MOG_VERSION}")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_BUNDLE_VERSION "${MOG_VERSION}")
	set_target_properties(MazeOfGalious PROPERTIES OUTPUT_NAME "Maze of Galious")
	# the bundled libSDL2-2.0.0.dylib has an @rpath install name
	set_target_properties(MazeOfGalious PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "@executable_path")

elseif (APPLE)
	source_group("macos" REGULAR_EXPRESSION "${CMAKE_CURRENT_SOURCE_DIR}/build/osx/Maze of Galious/SDLMain.+")
	set(MoGIcon "${CMAKE_CURRENT_SOURCE_DIR}/build/osx/Maze of Galious.icns")
	set_source_files_properties(${MoGIcon} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
	file(GLOB_RECURSE GRAPHICS_RES "${CMAKE_CURRENT_SOURCE_DIR}/graphics/*")
	file(GLOB_RECURSE ROOMS_RES "${CMAKE_CURRENT_SOURCE_DIR}/rooms/*")
	file(GLOB_RECURSE SOUND_RES "${CMAKE_CURRENT_SOURCE_DIR}/sound/*")
	add_executable(MazeOfGalious MACOSX_BUNDLE ${MoGIcon} ${SHARED_SOURCES} ${MAC_SOURCES} ${GRAPHICS_RES} ${ROOMS_RES} ${SOUND_RES})

	foreach(GRAPHICS_RES_FILE ${GRAPHICS_RES})
		file(RELATIVE_PATH GRAPHICS_RES_PATH "${CMAKE_CURRENT_SOURCE_DIR}/graphics" ${GRAPHICS_RES_FILE})
		get_filename_component(GRAPHICS_RES_PATH_STRIPPED "${GRAPHICS_RES_PATH}" DIRECTORY)
		set_property(SOURCE ${GRAPHICS_RES_FILE} PROPERTY MACOSX_PACKAGE_LOCATION "Resources/graphics/${GRAPHICS_RES_PATH_STRIPPED}")
	endforeach(GRAPHICS_RES_FILE)

	foreach(ROOMS_RES_FILE ${ROOMS_RES})
		set_property(SOURCE ${ROOMS_RES_FILE} PROPERTY MACOSX_PACKAGE_LOCATION "Resources/rooms")
	endforeach(ROOMS_RES_FILE)

	foreach(SOUND_RES_FILE ${SOUND_RES})
		file(RELATIVE_PATH SOUND_RES_PATH "${CMAKE_CURRENT_SOURCE_DIR}/sound" ${SOUND_RES_FILE})
		get_filename_component(SOUND_RES_PATH_STRIPPED "${SOUND_RES_PATH}" DIRECTORY)
		set_property(SOURCE ${SOUND_RES_FILE} PROPERTY MACOSX_PACKAGE_LOCATION "Resources/sound/${SOUND_RES_PATH_STRIPPED}")
	endforeach(SOUND_RES_FILE)

	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_BUNDLE_NAME "Maze of Galious")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_EXECUTABLE_NAME "Maze of Galious")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/build/osx/Info.plist.in")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_ICON_FILE "Maze of Galious.icns")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER "com.braingames.MazeofGalious")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_SHORT_VERSION_STRING "${MOG_VERSION}")
	set_target_properties(MazeOfGalious PROPERTIES MACOSX_BUNDLE_BUNDLE_VERSION "${MOG_VERSION}")
	set_target_properties(MazeOfGalious PROPERTIES OUTPUT_NAME "Maze of Galious")

else()
	add_executable(MazeOfGalious WIN32 ${SHARED_SOURCES})
endif()

target_link_libraries(MazeOfGalious ${SHARED_LIBS})

source_group("shared" REGULAR_EXPRESSION "${CMAKE_CURRENT_SOURCE_DIR}/sources/.+")
