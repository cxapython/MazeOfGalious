#ifndef MOG_IOS_CODE_H
#define MOG_IOS_CODE_H

// The alert is on the UIKit main thread, as is the game loop.
bool mog_ios_show_code_prompt(bool spell);
bool mog_ios_code_prompt_visible();
void mog_ios_submit_code(bool spell, const char *text);

#endif
