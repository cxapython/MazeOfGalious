#ifndef MOG_IOS_SAVE_H
#define MOG_IOS_SAVE_H

#include <stddef.h>

struct SDL_Palette;

enum MogSaveAction {
    MOG_NEW_GAME = 1,
    MOG_LOAD_AUTO = 2,
    MOG_OPEN_SAVE_LIST = 4,
    MOG_OPEN_GAME_SAVES = 8,
    MOG_PROMPT_CODE = 16,
    MOG_PROMPT_SPELL = 32,
    MOG_LOAD_SELECTED = 64,
    MOG_RESCUE_A6 = 128,
    MOG_OPEN_SETTINGS = 256,
    MOG_MENU_PAUSE = 512,
    MOG_MENU_BACK = 1024,
    MOG_RETURN_TITLE = 2048,
};

// Touch actions are latched so a tap can be shorter than a game tick.
void mog_ios_request_save_action(unsigned action);
unsigned mog_ios_take_save_actions();

enum MogSaveResult { MOG_SAVE_OK, MOG_SAVE_MISSING, MOG_SAVE_ERROR };
MogSaveResult mog_ios_read_save(bool selected, void *data, size_t size);
bool mog_ios_write_autosave(const void *data, size_t size);
bool mog_ios_checkpoint_location(const void *data, size_t size, int &world, int &x, int &y);

// The native library owns a frozen copy while the game is suspended.
bool mog_ios_show_saves(const void *data, size_t size, const unsigned char *pixels,
                        int width, int height, int pitch, const SDL_Palette *palette, bool rescue);
bool mog_ios_show_game_settings(bool in_room, bool paused, bool rescue);
bool mog_ios_save_menu_visible();
void mog_ios_finish_save_frame(const unsigned char *pixels, int pitch, const SDL_Palette *palette);
// Called on the main thread; writes only the last completed game tick.
void mog_ios_flush_autosave();

#endif
