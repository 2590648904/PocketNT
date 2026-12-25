// PocketNT's shell: the desktop that shell32 provides, and a taskbar. The taskbar of Windows 11 is an
// app package that needs the whole app platform, and Explorer does not start as the shell without it.
#include "logon.hpp"
#include "taskbar.hpp"
#include "wallpaper.hpp"

#include <objbase.h>
#include <shlobj.h>

#include <string>

// What shell32 asks of its host, as it calls it.
struct DeskTray : IUnknown {
    virtual UINT STDMETHODCALLTYPE AppBarGetState() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrayWindow(HWND *window) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDesktopWindow(HWND window) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVar(int var, DWORD value) = 0;
};

struct Tray final : DeskTray {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        *out = IsEqualIID(iid, IID_IUnknown) ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    // Lives as long as the process.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    UINT STDMETHODCALLTYPE AppBarGetState() override { return 0; }
    HRESULT STDMETHODCALLTYPE GetTrayWindow(HWND *window) override {
        *window = taskbar::window();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDesktopWindow(HWND window) override {
        taskbar::set_desktop(window);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetVar(int, DWORD) override { return S_OK; }
};

// To the desktop window; lParam: the taskbar is ready.
static constexpr UINT kTaskbarReady = WM_USER + 75;

// Also to it: the parts in wParam may load now.
static constexpr UINT kStartParts = WM_USER + 92;
static constexpr WPARAM kIcons = 2;  // 1 is a wallpaper, which would need the desktop compositor

static Tray g_tray;

// A new profile's folders get their desktop.ini, with the name in the language of Windows and the icon.
static void set_up_folders() {
    HANDLE t = CreateThread(nullptr, 0, [](void *) -> DWORD {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (const KNOWNFOLDERID &id : {FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Pictures,
                                        FOLDERID_Music, FOLDERID_Videos}) {
            wchar_t *path = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) &&
                GetFileAttributesW((std::wstring(path) + L"\\desktop.ini").c_str()) == INVALID_FILE_ATTRIBUTES) {
                CoTaskMemFree(path);
                path = nullptr;
                SHGetKnownFolderPath(id, KF_FLAG_CREATE | KF_FLAG_INIT, nullptr, &path);
            }
            CoTaskMemFree(path);
        }
        CoUninitialize();
        return 0;
    }, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    if (!wcscmp(line, L"logon")) return log_user_on();
    // One shell per session.
    if (GetShellWindow()) return 1;
    SetProcessDPIAware();
    if (FAILED(OleInitialize(nullptr))) return 2;

    using CreateDesktop = HANDLE(WINAPI *)(DeskTray *);
    using DesktopMessageLoop = BOOL(WINAPI *)(HANDLE);
    HMODULE shell = LoadLibraryW(L"shell32.dll");
    auto create = reinterpret_cast<CreateDesktop>(reinterpret_cast<void *>(GetProcAddress(shell, MAKEINTRESOURCEA(200))));
    auto loop = reinterpret_cast<DesktopMessageLoop>(reinterpret_cast<void *>(GetProcAddress(shell, MAKEINTRESOURCEA(201))));
    wallpaper::paint();
    if (!create || !loop || !taskbar::start()) return 3;
    HANDLE desktop = create(&g_tray);
    if (!desktop) return 4;
    // The desktop stays hidden until the taskbar says that it is there.
    if (HWND progman = taskbar::desktop()) {
        PostMessageW(progman, kStartParts, kIcons, 0);
        ShowWindow(progman, SW_SHOW);
        PostMessageW(progman, kTaskbarReady, 0, 1);
    }
    set_up_folders();
    loop(desktop);
    OleUninitialize();
    return 0;
}
