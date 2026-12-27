// \Device\PntAndroid, by which our shell hands files to Android's programs.
#pragma once
#include "../nt.hpp"

namespace pn {

// The input is "open" or "share", a tab, and a Windows path or an address, in UTF-16; or "menu" and a tab, for the app's menu.
NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len);

}  // namespace pn
