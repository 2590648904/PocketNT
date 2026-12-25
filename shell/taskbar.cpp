// The taskbar: a start button, a button for each window, and the clock.
#include "taskbar.hpp"
#include "wallpaper.hpp"

#include <objbase.h>

#include <shellapi.h>
#include <windowsx.h>

namespace taskbar {

constexpr COLORREF kBack = RGB(32, 32, 32), kHover = RGB(56, 56, 56), kActive = RGB(74, 74, 74),
                   kText = RGB(240, 240, 240), kAccent = RGB(76, 194, 255);
constexpr int kMaxWindows = 64;
constexpr UINT kTimer = 1;

enum Command : UINT { kExplorer = 1, kNotepad, kTaskManager, kCommandPrompt, kRegistry, kRun };

static HWND g_window, g_desktop, g_active;
static HWND g_windows[kMaxWindows];
static int g_count, g_hover = -1, g_dpi = 96;
static HFONT g_font;
static HANDLE g_ready;
static UINT g_shell_hook;

static int px(int v) { return MulDiv(v, g_dpi, 96); }

// Item 0 is the start button, the others are windows.
static RECT item_rect(int item) {
    RECT client;
    GetClientRect(g_window, &client);
    int start = px(48), clock = px(84);
    if (item == 0) return {0, 0, start, client.bottom};
    int room = client.right - start - clock, each = g_count ? room / g_count : room;
    if (each > px(168)) each = px(168);
    int left = start + (item - 1) * each;
    return {left, 0, left + each, client.bottom};
}

static int item_at(int x) {
    for (int i = 0; i <= g_count; i++) {
        RECT r = item_rect(i);
        if (x >= r.left && x < r.right) return i;
    }
    return -1;
}

static bool on_taskbar(HWND w) {
    if (!IsWindowVisible(w) || w == g_window || w == g_desktop) return false;
    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_APPWINDOW) return true;
    return !(ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) && !GetWindow(w, GW_OWNER) && GetWindowTextLengthW(w) > 0;
}

// Brings the list up to date; windows keep their places and new ones go last.
static void refresh() {
    HWND now[kMaxWindows];
    struct Found { HWND *list; int count; } found{now, 0};
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        auto &f = *reinterpret_cast<Found *>(p);
        if (on_taskbar(w)) f.list[f.count++] = w;
        return f.count < kMaxWindows;
    }, reinterpret_cast<LPARAM>(&found));
    int kept = 0;
    for (int i = 0; i < g_count; i++)
        for (int k = 0; k < found.count; k++)
            if (now[k] == g_windows[i]) {
                g_windows[kept++] = g_windows[i];
                now[k] = nullptr;
                break;
            }
    for (int k = found.count; k-- > 0 && kept < kMaxWindows;)
        if (now[k]) g_windows[kept++] = now[k];
    g_count = kept;
    HWND front = GetForegroundWindow();
    if (front && front != g_window) g_active = GetAncestor(front, GA_ROOTOWNER);
    InvalidateRect(g_window, nullptr, FALSE);
}

static HICON icon_of(HWND w) {
    DWORD_PTR icon = 0;
    static const WPARAM kinds[] = {ICON_SMALL2, ICON_SMALL, ICON_BIG};
    for (WPARAM kind : kinds)
        if (SendMessageTimeoutW(w, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG, 50, &icon) && icon)
            return reinterpret_cast<HICON>(icon);
    if (ULONG_PTR c = GetClassLongPtrW(w, GCLP_HICONSM)) return reinterpret_cast<HICON>(c);
    return reinterpret_cast<HICON>(GetClassLongPtrW(w, GCLP_HICON));
}

static void fill(HDC dc, const RECT &r, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

static void paint(HDC dc, const RECT &client) {
    fill(dc, client, kBack);
    SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, kText);

    RECT start = item_rect(0);
    if (g_hover == 0) fill(dc, start, kHover);
    int pane = px(8), gap = px(1), cx = (start.left + start.right) / 2, cy = client.bottom / 2;
    for (int row = 0; row < 2; row++)
        for (int col = 0; col < 2; col++) {
            int x = col ? cx + gap : cx - gap - pane, y = row ? cy + gap : cy - gap - pane;
            fill(dc, {x, y, x + pane, y + pane}, kAccent);
        }

    for (int i = 0; i < g_count; i++) {
        RECT r = item_rect(i + 1);
        bool active = g_windows[i] == g_active && !IsIconic(g_windows[i]);
        if (active || g_hover == i + 1) fill(dc, r, active ? kActive : kHover);
        if (active) fill(dc, {r.left, r.bottom - px(3), r.right, r.bottom}, kAccent);
        int side = px(16), x = r.left + px(8);
        if (HICON icon = icon_of(g_windows[i]))
            DrawIconEx(dc, x, (r.bottom - side) / 2, icon, side, side, 0, nullptr, DI_NORMAL);
        wchar_t title[128];
        InternalGetWindowText(g_windows[i], title, 128);
        RECT text{x + side + px(6), r.top, r.right - px(6), r.bottom};
        DrawTextW(dc, title, -1, &text, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    wchar_t line[80], date[40];
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, line, 40);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, 40, nullptr);
    RECT top{client.right - px(84), px(4), client.right - px(8), client.bottom / 2};
    RECT bottom{top.left, client.bottom / 2, top.right, client.bottom - px(4)};
    DrawTextW(dc, line, -1, &top, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    DrawTextW(dc, date, -1, &bottom, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

// Along the bottom of the screen; maximized windows stay above it.
static void place() {
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN), tall = px(40);
    RECT work{0, 0, w, h - tall};
    SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);
    SetWindowPos(g_window, HWND_TOPMOST, 0, h - tall, w, tall, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void open(const wchar_t *file, const wchar_t *args = nullptr) {
    ShellExecuteW(nullptr, nullptr, file, args, nullptr, SW_SHOWNORMAL);
}

static void start_menu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kExplorer, L"File Explorer");
    AppendMenuW(menu, MF_STRING, kNotepad, L"Notepad");
    AppendMenuW(menu, MF_STRING, kCommandPrompt, L"Command Prompt");
    AppendMenuW(menu, MF_STRING, kTaskManager, L"Task Manager");
    AppendMenuW(menu, MF_STRING, kRegistry, L"Registry Editor");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kRun, L"Run...");
    RECT bar;
    GetWindowRect(g_window, &bar);
    SetForegroundWindow(g_window);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN, bar.left, bar.top, 0,
                                  g_window, nullptr);
    DestroyMenu(menu);
    switch (command) {
        case kExplorer: open(L"explorer.exe", L"C:\\"); break;
        case kNotepad: open(L"notepad.exe"); break;
        case kCommandPrompt: open(L"cmd.exe"); break;
        case kTaskManager: open(L"taskmgr.exe"); break;
        case kRegistry: open(L"regedit.exe"); break;
        case kRun: {
            // shell32's own dialog, which it exports without a name.
            using RunDialog = void(WINAPI *)(HWND, HICON, PCWSTR, PCWSTR, PCWSTR, UINT);
            FARPROC run = GetProcAddress(GetModuleHandleW(L"shell32.dll"), MAKEINTRESOURCEA(61));
            if (run) reinterpret_cast<RunDialog>(reinterpret_cast<void *>(run))(g_window, nullptr, nullptr, nullptr, nullptr, 0);
            break;
        }
    }
}

// A click on the active window's button minimizes it; any other brings the window to the front.
static void click(int item) {
    if (item == 0) return start_menu();
    if (item < 1 || item > g_count) return;
    HWND w = g_windows[item - 1];
    if (w == g_active && !IsIconic(w)) {
        ShowWindowAsync(w, SW_MINIMIZE);
        g_active = nullptr;
    } else {
        if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
        SetForegroundWindow(GetLastActivePopup(w));
        g_active = w;
    }
    InvalidateRect(g_window, nullptr, FALSE);
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_shell_hook && msg) {
        refresh();
        return 0;
    }
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            RECT client;
            GetClientRect(w, &client);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bits = CreateCompatibleBitmap(dc, client.right, client.bottom);
            HGDIOBJ old = SelectObject(mem, bits), font = GetCurrentObject(mem, OBJ_FONT);
            paint(mem, client);
            BitBlt(dc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, font);
            SelectObject(mem, old);
            DeleteObject(bits);
            DeleteDC(mem);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER: refresh(); return 0;
        case WM_DISPLAYCHANGE:
            place();
            wallpaper::paint();
            return 0;
        case WM_SETTINGCHANGE:
            if (wp == SPI_SETDESKWALLPAPER) wallpaper::paint();
            return 0;
        case WM_LBUTTONUP: click(item_at(GET_X_LPARAM(lp))); return 0;
        case WM_MOUSEMOVE: {
            int item = item_at(GET_X_LPARAM(lp));
            if (item != g_hover) {
                g_hover = item;
                InvalidateRect(w, nullptr, FALSE);
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_hover = -1;
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static DWORD WINAPI run(void *) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_dpi = static_cast<int>(GetDpiForSystem());
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof metrics;
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0);
    g_font = CreateFontIndirectW(&metrics.lfMessageFont);

    // Programs look for the taskbar by this class name.
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof cls;
    cls.style = CS_DBLCLKS;
    cls.lpfnWndProc = proc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszClassName = L"Shell_TrayWnd";
    RegisterClassExW(&cls);
    g_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0,
                               0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
    if (g_window) {
        place();
        g_shell_hook = RegisterWindowMessageW(L"SHELLHOOK");
        RegisterShellHookWindow(g_window);
        SetTimer(g_window, kTimer, 1000, nullptr);
    }
    SetEvent(g_ready);
    MSG msg;
    while (g_window && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

bool start() {
    g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    if (!thread) return false;
    CloseHandle(thread);
    WaitForSingleObject(g_ready, INFINITE);
    return g_window != nullptr;
}

HWND window() { return g_window; }

void set_desktop(HWND desktop) { g_desktop = desktop; }
HWND desktop() { return g_desktop; }

}
