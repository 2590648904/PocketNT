// The activation context every process starts with.
//
// Windows builds it in csrss from the program's manifest and the assemblies in WinSxS. The one
// assembly programs ask for in practice is version 6 of the common controls, and the comctl32.dll
// in our System32 is that version, so one fixed context serves every program: it maps the class
// names of the controls to versioned names owned by comctl32.dll. user32 does the rest: when a
// versioned class is not registered yet it loads the DLL and has it register the class.
//
// The layouts are the documented ACTIVATION_CONTEXT_* structures; offsets are from the start of the
// data, or of the section inside a section.
#include <algorithm>
#include <cstring>

#include "boot.hpp"
#include "log.hpp"
#include "vm.hpp"

namespace pn {

namespace {

constexpr const char16_t* kClasses[] = {
    u"Button", u"ComboBox", u"ComboBoxEx32", u"ComboLBox", u"Edit", u"ListBox", u"NativeFontCtl",
    u"ReBarWindow32", u"ScrollBar", u"Static", u"SysAnimate32", u"SysDateTimePick32", u"SysHeader32",
    u"SysIPAddress32", u"SysLink", u"SysListView32", u"SysMonthCal32", u"SysPager", u"SysTabControl32",
    u"SysTreeView32", u"ToolbarWindow32", u"msctls_hotkey32", u"msctls_progress32", u"msctls_statusbar32",
    u"msctls_trackbar32", u"msctls_updown32", u"tooltips_class32",
};
constexpr char16_t kVersion[] = u"6.0.26100.4202!";
constexpr char16_t kDll[] = u"comctl32.dll";
constexpr char16_t kIdentity[] =
    u"Microsoft.Windows.Common-Controls,language=\"*\",processorArchitecture=\"arm64\","
    u"publicKeyToken=\"6595b64144ccf1df\",type=\"win32\",version=\"6.0.26100.4202\"";

struct Blob {
    std::vector<u8> b;
    u32 reserve(u32 n) {
        b.resize((b.size() + 7) & ~size_t(7));
        u32 at = static_cast<u32>(b.size());
        b.resize(at + n);
        return at;
    }
    void put(u32 at, std::initializer_list<u32> v) { std::memcpy(&b[at], v.begin(), v.size() * 4); }
    u32 str(const std::u16string& s) {
        u32 at = reserve(static_cast<u32>(s.size() * 2 + 2));
        std::memcpy(&b[at], s.data(), s.size() * 2);
        return at;
    }
};

u32 hash_x65599(const std::u16string& s) {
    u32 h = 0;
    for (char16_t ch : s) h = h * 65599 + (ch >= u'a' && ch <= u'z' ? ch - 32 : ch);
    return h;
}

}  // namespace

std::vector<u8> default_activation_context() {
    Blob o;
    u32 head = o.reserve(0x20), toc = o.reserve(0x10), entries = o.reserve(2 * 0x10);
    // The assembly roster: entry 0 is unused, 1 is the program, 2 the common controls.
    u32 roster = o.reserve(0x14), assemblies = o.reserve(3 * 0x18);

    // Section 1: what is known of each assembly.
    u32 info = o.reserve(0x2C), info_list = o.reserve(2 * 0x18);
    for (u32 i = 0; i < 2; ++i) {
        std::u16string id = i ? kIdentity : u"PocketNT.Program,type=\"win32\",version=\"1.0.0.0\"";
        u32 name = o.str(id), bytes = static_cast<u32>(id.size() * 2);
        u32 d = o.reserve(0x78);
        o.put(d, {0x78, i ? 0u : 1u, bytes, name - info});
        o.put(info_list + i * 0x18, {hash_x65599(id), name - info, bytes, d - info, 0x78, i + 1});
        o.put(assemblies + (i + 1) * 0x18, {i ? 0u : 2u, hash_x65599(id), name, bytes, d, 0x78});
    }
    o.put(info, {0x64487353, 0x2C, 1, 1, 1, 2, info_list - info, 1, 0, 0, 0});
    u32 info_end = static_cast<u32>(o.b.size());

    // Section 3: window classes, sorted by hash.
    std::vector<std::u16string> names(std::begin(kClasses), std::end(kClasses));
    std::sort(names.begin(), names.end(), [](auto& a, auto& b) { return hash_x65599(a) < hash_x65599(b); });
    u32 n = static_cast<u32>(names.size());
    u32 sec = o.reserve(0x2C), list = o.reserve(n * 0x18);
    u32 dll = o.str(kDll);
    for (u32 i = 0; i < n; ++i) {
        u32 key = o.str(names[i]);
        u32 d = o.reserve(0x18);
        std::u16string v = kVersion + names[i];
        u32 vn = o.str(v);
        o.put(d, {0x18, 0, static_cast<u32>(v.size() * 2), vn - d, sizeof(kDll) - 2, dll - sec});
        o.put(list + i * 0x18, {hash_x65599(names[i]), key - sec, static_cast<u32>(names[i].size() * 2), d - sec, 0x18, 2});
    }
    // Case-insensitive, entries in hash order, x65599 hashes.
    o.put(sec, {0x64487353, 0x2C, 1, 1, 3, n, list - sec, 1, 0, 0, 0});

    u32 total = static_cast<u32>(o.b.size());
    o.put(assemblies, {1, 0, 0, 0, 0, 0});  // invalid
    o.put(roster, {0x14, 1, 3, assemblies, info});
    o.put(entries, {1, info, info_end - info, 1, 3, sec, total - sec, 1});
    o.put(toc, {0x10, 2, entries, 2});
    o.put(head, {0x78746341, 0x20, 1, total, toc, 0, roster, 0});
    return std::move(o.b);
}

}  // namespace pn
