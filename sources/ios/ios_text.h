#ifndef MOG_IOS_TEXT_H
#define MOG_IOS_TEXT_H

#include <stddef.h>

enum MogIosTextStyle {
    MOG_TEXT_BODY, MOG_TEXT_HEADING, MOG_TEXT_HUD, MOG_TEXT_NUMBER, MOG_TEXT_NOTICE
};

// Text is recorded in game coordinates, then placed over the final SDL view.
bool mog_ios_native_text_enabled();
void mog_ios_clear_text();
void mog_ios_clip_text_left(int x);
void mog_ios_print_text(const char *text, size_t bytes, int x, int y, int width,
                        MogIosTextStyle style = MOG_TEXT_BODY, bool centered = false);

struct MogIosTextVisual {
    const char *text;
    float x, y, width, height;
    float clip_x, clip_y, clip_width, clip_height;
    MogIosTextStyle style;
    bool centered;
};
void mog_ios_uikit_draw_text(const MogIosTextVisual *labels, size_t count);

#endif
