#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <cstdint>

// A picture to draw into, with the few things the shell's windows are made of.
class Canvas {
public:
    Canvas(int width, int height);
    ~Canvas();
    Canvas(const Canvas &) = delete;
    Canvas &operator=(const Canvas &) = delete;

    void fill(const RECT &r, COLORREF color);
    // With smooth corners, over what is there.
    void round(const RECT &r, int radius, COLORREF color, int alpha = 255);
    void text(const wchar_t *text, RECT r, COLORREF color, HFONT font, UINT format = 0);
    void icon(HICON icon, int x, int y, int size);
    // A character of Windows' symbol font, in the middle of r.
    void symbol(wchar_t c, RECT r, COLORREF color, int size);
    // Makes the picture a floating panel: round corners, a thin border, and nothing around it.
    void panel(int radius, COLORREF border);
    // Shows it as the content of a layered window.
    void show(HWND window, int x, int y, int alpha = 255) const;

    HDC dc = nullptr;
    int width, height;

private:
    // How much of the pixel is inside, 0 to 1.
    static float coverage(float x, float y, const RECT &r, float radius);
    uint32_t *pixels_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_ = nullptr;
};
