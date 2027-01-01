#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

namespace wallpaper {
void paint();  // reads the user's setting again; needs COM
void fit(LPARAM size);  // the same for a screen of another size, as WM_DISPLAYCHANGE tells it. The kernel shows nothing of that screen before (resize_screen)
}
