// A button of the caption and a scroll bar are held down while timers run out. Nothing takes those timers meanwhile, and the
// button has to come up all the same: it is let go by another thread, as by a finger.
#include <windows.h>
#include <cstdio>

static int g_ticks, g_scrolled;

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_TIMER) return ++g_ticks, 0;
    if (m == WM_SYSCOMMAND) printf("command %x\n", static_cast<unsigned>(wp & 0xFFF0));
    if (m == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_CLOSE) return 0;
    if (m == WM_VSCROLL && LOWORD(wp) == SB_ENDSCROLL) return printf("scrolled, %s\n", g_scrolled ? "with steps" : "without a step"), 0;
    if (m == WM_VSCROLL) return ++g_scrolled, 0;
    return DefWindowProcW(w, m, wp, lp);
}

static void mouse(DWORD flags) {
    INPUT i{};
    i.type = INPUT_MOUSE;
    i.mi.dwFlags = flags;
    SendInput(1, &i, sizeof i);
}

static DWORD WINAPI let_go(void*) {
    Sleep(400);
    mouse(MOUSEEVENTF_LEFTUP);
    return 0;
}

static void pump(DWORD ms) {
    MSG m;
    for (const DWORD until = GetTickCount() + ms; static_cast<int>(until - GetTickCount()) > 0; Sleep(5))
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

static void press(int x, int y) {
    SetCursorPos(x, y);
    pump(50);
    mouse(MOUSEEVENTF_LEFTDOWN);
    HANDLE t = CreateThread(nullptr, 0, let_go, nullptr, 0, nullptr);
    const DWORD start = GetTickCount();
    pump(100);  // the system's own loop runs in here until the button is up
    WaitForSingleObject(t, INFINITE);
    pump(100);
    const DWORD took = GetTickCount() - start;
    printf("%s\n", took < 3000 ? "let go in time" : "let go late");
    CloseHandle(t);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW c{};
    c.lpfnWndProc = proc, c.lpszClassName = L"pressed";
    RegisterClassW(&c);
    HWND w = CreateWindowW(L"pressed", L"pressed", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_VSCROLL, 100, 100, 500, 400, nullptr, nullptr, nullptr, nullptr);
    SetScrollRange(w, SB_VERT, 0, 100, TRUE);
    SetForegroundWindow(w);
    for (UINT i = 1; i <= 3; ++i) SetTimer(w, i, 50 * i, nullptr);
    pump(200);
    RECT r;
    GetWindowRect(w, &r);
    int x = r.right - 1;
    const int y = r.top + 16;
    while (x > r.left && SendMessageW(w, WM_NCHITTEST, 0, MAKELPARAM(x, y)) != HTCLOSE) --x;
    press(x - 8, y);
    SCROLLBARINFO s{};
    s.cbSize = sizeof s;
    GetScrollBarInfo(w, OBJID_VSCROLL, &s);
    press((s.rcScrollBar.left + s.rcScrollBar.right) / 2, s.rcScrollBar.bottom - 6);
    pump(200);
    printf("timers %s\n", g_ticks > 5 ? "ran" : "did not run");
}
