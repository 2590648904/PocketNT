// What Android's keyboard types, for a program with a low-level keyboard hook, as Remote Desktop is: a letter is its key, with the
// scan code, which is all that such a program passes on. A character without a key stays VK_PACKET.
#include <windows.h>

#include <cstdio>

static WORD g_key, g_scan;  // the last key that the hook saw go down, other than Shift
static bool g_shift;

static LRESULT CALLBACK hook(int code, WPARAM wp, LPARAM lp) {
    auto *k = reinterpret_cast<KBDLLHOOKSTRUCT *>(lp);
    if (code == HC_ACTION && wp == WM_KEYDOWN) {
        if (k->vkCode == VK_SHIFT || k->vkCode == VK_LSHIFT || k->vkCode == VK_RSHIFT) g_shift = true;
        else g_key = static_cast<WORD>(k->vkCode), g_scan = static_cast<WORD>(k->scanCode);
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

// The app sends what is typed in lines. Here they come from a file, which POCKETNT_INPUT names.
static void type(const char *what, const char *lines) {
    g_key = g_scan = 0, g_shift = false;
    HANDLE f = CreateFileW(L"C:\\t\\input.txt", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    DWORD n = 0;
    WriteFile(f, lines, lstrlenA(lines), &n, nullptr);
    CloseHandle(f);
    WORD key = 0, scan = 0;  // of the message
    for (const ULONGLONG end = GetTickCount64() + 5000; !key && GetTickCount64() < end; Sleep(10))
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE); DispatchMessageW(&m))
            if (m.message == WM_KEYDOWN && m.wParam != VK_SHIFT) key = static_cast<WORD>(m.wParam), scan = HIWORD(m.lParam) & 0xFF;
    // Which scan code it is depends on the language of Windows.
    const bool own = scan && scan == MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
    printf("%s: key %x, %s, shift %d; the hook saw %s\n", what, key, own ? "its scan code" : scan ? "another scan code" : "no scan code", g_shift,
           !g_key ? "nothing" : g_key == key && g_scan == scan ? "the same" : "something else");
}

int main() {
    HWND w = CreateWindowExW(0, L"EDIT", L"", WS_POPUP | WS_VISIBLE, 0, 0, 200, 40, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(w);
    SetFocus(w);
    if (!SetWindowsHookExW(WH_KEYBOARD_LL, hook, GetModuleHandleW(nullptr), 0)) printf("no hook: %lu\n", GetLastError());
    type("a letter", "t a\n");
    type("a capital", "t A\n");
    type("a character without a key", "t \xE4\xB8\xAD\n");
    type("Backspace", "k 8 1\nk 8 0\n");
    return 0;
}
