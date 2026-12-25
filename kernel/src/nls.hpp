#pragma once
// Code page conversion from the Windows NLS tables (System32\C_<cp>.NLS), plus UTF-8.
#include <string>

#include "nt.hpp"

namespace pn {

std::u16string cp_to_utf16(u32 cp, const std::string& bytes);
std::string cp_from_utf16(u32 cp, const std::u16string& text);
// Length in bytes of the character starting at s[0] in code page cp (1 or 2; UTF-8 up to 4).
size_t cp_char_len(u32 cp, const unsigned char* s, size_t avail);

}  // namespace pn
