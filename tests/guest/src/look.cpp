// What programs measure and draw with: frames, dialog units, Windows' own icons, HALFTONE stretching.
// And a file opened only to append.
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>

static void frames() {
    static const struct {
        const char *name;
        DWORD style, ex;
    } kinds[] = {
        {"overlapped", WS_OVERLAPPEDWINDOW, 0},
        {"caption", WS_POPUP | WS_CAPTION | WS_SYSMENU, 0},
        {"dialog", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, WS_EX_DLGMODALFRAME},
        {"tool window", WS_POPUP | WS_CAPTION, WS_EX_TOOLWINDOW},
        {"dialog frame", WS_POPUP | WS_DLGFRAME, 0},
        {"sizing only", WS_POPUP | WS_THICKFRAME, 0},
        {"border", WS_POPUP | WS_BORDER, 0},
        {"client edge", WS_CHILD, WS_EX_CLIENTEDGE},
        {"static edge", WS_CHILD, WS_EX_STATICEDGE},
    };
    for (const auto &k : kinds) {
        RECT r{}, w, c;
        AdjustWindowRectEx(&r, k.style, FALSE, k.ex);
        HWND h = CreateWindowExW(k.ex, L"STATIC", L"", k.style, 100, 100, 400, 300,
                                 k.style & WS_CHILD ? GetDesktopWindow() : nullptr, nullptr, nullptr, nullptr);
        GetWindowRect(h, &w);
        GetClientRect(h, &c);
        MapWindowPoints(h, nullptr, reinterpret_cast<POINT *>(&c), 2);
        const bool same = w.left - c.left == r.left && w.top - c.top == r.top && w.right - c.right == r.right &&
                          w.bottom - c.bottom == r.bottom;
        printf("%s: %ld,%ld,%ld,%ld %s\n", k.name, r.left, r.top, r.right, r.bottom, same ? "as created" : "but created otherwise");
        DestroyWindow(h);
    }
}

struct Picture {
    HDC dc;
    HBITMAP bitmap;
    DWORD *pixels;
    Picture(int w, int h) {
        BITMAPINFO info{{sizeof(BITMAPINFOHEADER), w, -h, 1, 32}};
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void **>(&pixels), nullptr, 0);
        SelectObject(dc, bitmap);
    }
};

static int drawn(HICON icon) {
    Picture p(32, 32);
    for (int i = 0; i < 1024; ++i) p.pixels[i] = 0x123456;
    DrawIconEx(p.dc, 0, 0, icon, 32, 32, 0, nullptr, DI_NORMAL);
    GdiFlush();
    int n = 0;
    for (int i = 0; i < 1024; ++i) n += (p.pixels[i] & 0xFFFFFF) != 0x123456;
    return n;
}

static void icons() {
    static const int ids[] = {32512, 32513, 32514, 32515, 32516, 32518};
    for (int id : ids) {
        HICON icon = LoadIconW(nullptr, MAKEINTRESOURCEW(id)), copy = CopyIcon(icon);
        const int n = drawn(icon);
        printf("icon %d: %s, its copy %s\n", id, n > 200 && n <= 1024 ? "drawn" : "not drawn", drawn(copy) == n ? "too" : "differs");
        DestroyIcon(copy);
    }
    printf("arrow: %s\n", LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) ? "there" : "missing");
}

static void stretching() {
    Picture from(8, 4), to(4, 2);
    for (int i = 0; i < 32; ++i) from.pixels[i] = i % 2 ? 0x00FF8000 : 0x00000040;
    for (int mode : {COLORONCOLOR, HALFTONE}) {
        SetStretchBltMode(to.dc, mode);
        StretchBlt(to.dc, 0, 0, 4, 2, from.dc, 0, 0, 8, 4, SRCCOPY);
        GdiFlush();
        bool even = true;
        for (int i = 1; i < 8; ++i) even = even && to.pixels[i] == to.pixels[0];
        const DWORD p = to.pixels[0] & 0xFFFFFF;
        if (mode == HALFTONE) printf("halftone: %s, %s\n", even ? "even" : "uneven", p == 0x804020 ? "the average" : "something else");
        else printf("colour on colour: %s, %s\n", even ? "even" : "uneven", p == 0x40 || p == 0xFF8000 ? "one of the pixels" : "something else");
    }
}

static void appending() {
    static const wchar_t name[] = L"c:\\t\\append.txt";
    DeleteFileW(name);
    char b[32]{};
    DWORD n;
    for (const char *s : {"one ", "two ", "three"}) {
        HANDLE h = CreateFileW(name, FILE_APPEND_DATA, 0, nullptr, OPEN_ALWAYS, 0, nullptr);
        WriteFile(h, s, static_cast<DWORD>(strlen(s)), &n, nullptr);
        CloseHandle(h);
    }
    HANDLE h = CreateFileW(name, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    ReadFile(h, b, sizeof b - 1, &n, nullptr);
    CloseHandle(h);
    printf("appended: %s\n", b);
}

int main() {
    const LONG units = GetDialogBaseUnits();
    printf("dialog units: %d x %d\n", LOWORD(units), HIWORD(units));
    frames();
    icons();
    stretching();
    appending();
}
