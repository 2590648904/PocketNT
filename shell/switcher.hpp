#pragma once
#include "ui.hpp"

// Alt+Tab, Task View, and Virtual Desktops (Desktop 1, Desktop 2, ...).
namespace switcher {
void init();  // on the taskbar's thread
void step(bool back);  // Alt+Tab, once more
void toggle();
void fit();  // to the screen and the colours as they are now
void hide();
// Captures a scaled thumbnail of a visible non-minimized window (or null if minimized/empty).
Canvas *capture(HWND w, int max_w, int max_h);

int desktop_count();
int current_desktop();
int desktop_number(int index);
void switch_desktop(int index);
void add_desktop(bool enter = true);
void close_desktop(int index);
void move_window_to_desktop(HWND w, int target_index);
void restore_all_desktops();
}
