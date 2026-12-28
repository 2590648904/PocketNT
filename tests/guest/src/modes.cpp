// The screen's modes: the usual ones are listed, a program can switch to one, and the screen has its own again afterwards.
#include <windows.h>
#include <dxgi.h>

#include <cstdio>

static int g_told;
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_DISPLAYCHANGE) printf("told: %d x %d, %d bits\n", LOWORD(lp), HIWORD(lp), (int)wp), g_told++;
    return DefWindowProcW(w, m, wp, lp);
}
static void messages(int most) {
    MSG m;
    for (int i = 0; i < 100 && g_told < most; i++, Sleep(10))
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}
static void now(const char *when) {
    DEVMODEW d{};
    d.dmSize = sizeof d;
    EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &d);
    printf("%s: %lu x %lu, metrics %d x %d\n", when, d.dmPelsWidth, d.dmPelsHeight, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
}
static LONG change(int w, int h, DWORD flags) {
    DEVMODEW d{};
    d.dmSize = sizeof d;
    d.dmPelsWidth = w, d.dmPelsHeight = h, d.dmBitsPerPel = 32;
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    return ChangeDisplaySettingsW(&d, flags);
}

int main(int argc, char **) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) return printf("another program: %ld\n", change(800, 600, CDS_FULLSCREEN)), 0;
    DEVMODEW d{};
    d.dmSize = sizeof d;
    printf("modes:");
    for (int i = 0; EnumDisplaySettingsW(nullptr, i, &d); i++) printf(" %lux%lu", d.dmPelsWidth, d.dmPelsHeight);
    printf("\n");
    IDXGIFactory *f = nullptr;
    IDXGIAdapter *a = nullptr;
    IDXGIOutput *o = nullptr;
    CreateDXGIFactory(__uuidof(IDXGIFactory), reinterpret_cast<void **>(&f));
    if (f && !f->EnumAdapters(0, &a) && !a->EnumOutputs(0, &o)) {
        DXGI_MODE_DESC m[64];
        UINT n = 64;
        HRESULT r = o->GetDisplayModeList(DXGI_FORMAT_B8G8R8A8_UNORM, 0, &n, m);
        printf("dxgi: %lx,", r);
        for (UINT i = 0; !r && i < n; i++) printf(" %ux%u", m[i].Width, m[i].Height);
        printf("\n");
    }
    WNDCLASSW c{};
    c.lpfnWndProc = proc, c.lpszClassName = L"modes";
    RegisterClassW(&c);
    CreateWindowW(L"modes", L"modes", WS_POPUP | WS_VISIBLE, 0, 0, 200, 200, 0, 0, 0, 0);
    now("first");
    printf("test: %ld, not there: %ld\n", change(640, 480, CDS_TEST), change(123, 456, 0));
    now("still");
    printf("change: %ld\n", change(640, 480, CDS_FULLSCREEN));
    now("then");
    messages(1);
    printf("back: %ld\n", ChangeDisplaySettingsW(nullptr, 0));
    now("last");
    messages(2);
    wchar_t self[MAX_PATH + 8];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    lstrcatW(self, L" x");
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi;
    CreateProcessW(nullptr, self, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    WaitForSingleObject(pi.hProcess, INFINITE);
    Sleep(500);
    now("after it");
}
