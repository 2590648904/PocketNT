// An icon in the notification area, and what the taskbar tells about itself. Needs the desktop.
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

static const UINT kCallback = WM_APP + 1;
static FILE *g_out;

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == kCallback && LOWORD(lp) != WM_MOUSEMOVE) {
        fprintf(g_out, "icon %d: %x at %d, %d\n", HIWORD(lp), LOWORD(lp), (short)LOWORD(wp), (short)HIWORD(wp));
        fflush(g_out);
        if (LOWORD(lp) == WM_CONTEXTMENU) PostQuitMessage(0);
    }
    if (m == WM_TIMER) PostQuitMessage(1);
    return DefWindowProcW(w, m, wp, lp);
}

int main(int argc, char **argv) {
    g_out = fopen("C:\\t\\tray.out", "w");
    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.lpszClassName = L"tray";
    RegisterClassW(&c);
    HWND w = CreateWindowW(L"tray", L"tray", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n;
    n.hWnd = w;
    n.uID = 7;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = kCallback;
    n.hIcon = LoadIconW(0, MAKEINTRESOURCEW(32516));
    wcscpy(n.szTip, L"A test icon");
    fprintf(g_out, "add: %d\n", Shell_NotifyIconW(NIM_ADD, &n));
    fprintf(g_out, "add again: %d\n", Shell_NotifyIconW(NIM_ADD, &n));
    n.uVersion = NOTIFYICON_VERSION_4;
    fprintf(g_out, "version: %d\n", Shell_NotifyIconW(NIM_SETVERSION, &n));
    n.uFlags = NIF_INFO;
    wcscpy(n.szInfoTitle, L"Backup finished");
    wcscpy(n.szInfo, L"All 1,204 files were copied. Nothing was left out, and the next backup is tomorrow at 9:00.");
    n.dwInfoFlags = NIIF_INFO;
    fprintf(g_out, "notify: %d\n", Shell_NotifyIconW(NIM_MODIFY, &n));
    NOTIFYICONIDENTIFIER id{sizeof id, w, 7};
    RECT r{};
    HRESULT hr = Shell_NotifyIconGetRect(&id, &r);
    fprintf(g_out, "icon rect: %lx, %ld x %ld\n", hr, r.right - r.left, r.bottom - r.top);
    APPBARDATA b{sizeof b};
    UINT_PTR ok = SHAppBarMessage(ABM_GETTASKBARPOS, &b);
    fprintf(g_out, "taskbar: %d, edge %u, %ld,%ld to %ld,%ld\n", (int)ok, b.uEdge, b.rc.left, b.rc.top, b.rc.right, b.rc.bottom);
    fflush(g_out);
    SetTimer(w, 1, argc > 1 ? atoi(argv[1]) * 1000 : 30000, 0);
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) DispatchMessageW(&m);
    fprintf(g_out, "delete: %d\n", Shell_NotifyIconW(NIM_DELETE, &n));
    fprintf(g_out, "delete again: %d\n", Shell_NotifyIconW(NIM_DELETE, &n));
    fclose(g_out);
    return 0;
}
