// The mouse rests, and the window under it changes: one opens, closes, moves, comes to the front. The window that is under the mouse then
// hears of it by WM_MOUSEMOVE, and the one that was, if it asked, by WM_MOUSELEAVE: many programs take a press only where they saw the
// mouse before. A window that lets the mouse through, as a tooltip in place does, takes nothing from the one below.
#include <windows.h>
#include <cstdio>
#include <cstring>

enum { Low, Child, High, Clear, kAll };
static const char* const kNames[] = {"low", "child", "high", "clear"};
static HWND g_windows[kAll];
static int g_moves[kAll], g_left[kAll], g_pressed[kAll];

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    int k = 0;
    while (k < kAll && g_windows[k] != w) ++k;
    if (k == kAll) return DefWindowProcW(w, m, wp, lp);
    if (k == Clear && m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_LBUTTONDOWN) ++g_pressed[k];
    if (m == WM_MOUSELEAVE) ++g_left[k];
    if (m == WM_MOUSEMOVE) {
        ++g_moves[k];
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
        TrackMouseEvent(&t);
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void look(const char* what, bool moves = true) {  // without moves: only if they do not end
    memset(g_moves, 0, sizeof g_moves), memset(g_left, 0, sizeof g_left), memset(g_pressed, 0, sizeof g_pressed);
    MSG m;
    for (const DWORD until = GetTickCount() + 300; static_cast<int>(until - GetTickCount()) > 0; Sleep(5))
        for (int n = 0; n < 100 && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE); ++n) DispatchMessageW(&m);
    printf("%s:", what);
    for (int k = 0; k < kAll; ++k) {
        if (g_moves[k] && (moves || g_moves[k] > 5)) printf(" on %s", kNames[k]);
        if (g_moves[k] > 5) printf(" again and again");
        if (g_pressed[k]) printf(" pressed on %s", kNames[k]);
    }
    for (int k = 0; k < kAll; ++k)
        if (g_left[k]) printf(", left %s", kNames[k]);
    puts("");
}

static void mouse(DWORD flags, int x = 0) {
    INPUT i{};
    i.type = INPUT_MOUSE;
    i.mi.dwFlags = flags, i.mi.dx = x;
    SendInput(1, &i, sizeof i);
}

static void show(int k, bool open) { ShowWindow(g_windows[k], open ? SW_SHOWNA : SW_HIDE); }
static void place(int k, int x, int y, UINT flags) { SetWindowPos(g_windows[k], HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | flags); }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW c{};
    c.lpfnWndProc = proc, c.lpszClassName = L"resting";
    RegisterClassW(&c);
    for (int k = 0; k < kAll; ++k)
        g_windows[k] = CreateWindowW(L"resting", L"", k == Child ? WS_CHILD : WS_POPUP, k == Child ? 0 : 200, k == Child ? 0 : 200, 200, 200, k == Child ? g_windows[Low] : nullptr, nullptr, nullptr, nullptr);
    show(Low, true);
    SetCursorPos(299, 300);
    mouse(MOUSEEVENTF_MOVE, 1);
    look("the mouse moves");
    show(High, true);
    look("a window opens");
    show(High, false);
    look("it closes");
    mouse(MOUSEEVENTF_LEFTDOWN), mouse(MOUSEEVENTF_LEFTUP);
    look("a click");
    show(Child, true);
    look("a child opens");
    show(Child, false);
    look("it closes");
    place(High, 600, 200, SWP_SHOWWINDOW);
    look("a window opens elsewhere");
    place(High, 250, 250, 0);
    look("it moves under the mouse");
    place(Low, 0, 0, SWP_NOMOVE);
    look("the other one comes to the front");
    place(Clear, 200, 200, SWP_SHOWWINDOW);
    look("one opens that lets the mouse through", false);
    show(Clear, false);
    look("it closes", false);
    DestroyWindow(g_windows[Low]);
    look("the front one is destroyed");
}
