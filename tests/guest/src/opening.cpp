// That files open: what Windows would start for a type is in the image, also where the type belongs to a program that is not.
// And the picture of the desktop: it is kept, and windows hear of a new one.
#include <windows.h>
#include <shlwapi.h>

#include <cstdio>
#include <cwchar>
#include <initializer_list>

static bool heard;

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SETTINGCHANGE && wp == SPI_SETDESKWALLPAPER) heard = true;
    return DefWindowProcW(w, msg, wp, lp);
}

int main() {
    for (const wchar_t* type : {L".txt", L".jpg", L".png", L".tif", L".mp4", L".mkv", L".mp3", L".wav", L".pdf", L".html", L".log", L".docx",
                                L"ms-settings", L"mailto", L"https"}) {
        wchar_t program[MAX_PATH] = L"";
        DWORD n = MAX_PATH;
        const HRESULT found = AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, type, L"open", program, &n);
        if (FAILED(found)) AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, type, nullptr, program, &(n = MAX_PATH));
        printf("%ls: %s\n", type, !*program ? "nothing opens it" : GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES ? "its program is missing" : "opens");
    }

    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.lpszClassName = L"opening";
    RegisterClassW(&c);
    CreateWindowW(L"opening", L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, nullptr, nullptr);
    wchar_t before[MAX_PATH] = L"", now[MAX_PATH] = L"", mine[] = L"C:\\t\\opening.bmp";
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, before, 0);
    printf("set: %d\n", SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, mine, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE));
    MSG m;
    for (DWORD end = GetTickCount() + 2000; !heard && GetTickCount() < end; Sleep(10))
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, now, 0);
    printf("kept: %d, heard: %d\n", !wcscmp(now, mine), heard);
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, before, SPIF_UPDATEINIFILE);
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, now, 0);
    printf("put back: %d\n", !wcscmp(now, before));
    return 0;
}
