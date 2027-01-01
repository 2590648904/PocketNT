#pragma once
#include "ui.hpp"

// The taskbar's right-side system status cluster (network, volume, battery) and its quick-status flyout.
namespace status {

void init();
bool refresh();          // polls battery, volume and network; true if what is shown on the taskbar changed
int width(bool percent);  // on the taskbar, with what is left of the battery as a number or only as a picture
void draw(Canvas &c, const RECT &r, bool hover, bool percent);
void tip(wchar_t *out, int cap);
bool shown();            // whether the quick-status flyout is open
void toggle();           // opens or closes the quick-status flyout
void hide();
void fit();              // to the screen and the colours as they are now
void wheel(int delta);   // adjusts master volume from a mouse wheel on the taskbar cluster

}  // namespace status
