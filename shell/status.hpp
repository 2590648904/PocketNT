#pragma once
#include "ui.hpp"

// The taskbar's right-side system status cluster (network, volume, battery) and its quick-status flyout.
namespace status {

void init();
bool refresh();          // polls battery, volume and network; true if what is shown on the taskbar changed
int width();             // total pixel width needed on the taskbar
void draw(Canvas &c, const RECT &r, bool hover);
void tip(wchar_t *out, int cap);
bool shown();            // whether the quick-status flyout is open
bool has_android();      // true when connected to Android (PocketNT app menu lives inside Quick Settings)
void toggle();           // opens or closes the quick-status flyout
void hide();
void wheel(int delta);   // adjusts master volume from a mouse wheel on the taskbar cluster

}  // namespace status
