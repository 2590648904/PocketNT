// Messages between threads: what each way of sending waits for, and what comes back.
#include <windows.h>

#include <cstdio>

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_USER) return static_cast<LRESULT>(wp + lp);
    if (msg == WM_USER + 1) return static_cast<LRESULT>(InSendMessageEx(nullptr));
    if (msg == WM_USER + 2) PostQuitMessage(0);
    if (msg == WM_USER + 3) {
        bool ok = ReplyMessage(11);
        WaitForSingleObject(reinterpret_cast<HANDLE>(wp), 5000);
        printf("replied: %d, now %u\n", ok, static_cast<unsigned>(InSendMessageEx(nullptr)));
        return 12;
    }
    if (msg == WM_USER + 4) {
        SetEvent(reinterpret_cast<HANDLE>(wp));
        Sleep(9000);
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static HWND make() {
    WNDCLASSW c = {};
    c.lpfnWndProc = window_proc;
    c.lpszClassName = L"messages";
    c.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&c);
    return CreateWindowW(L"messages", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
}

static HWND g_other;
static DWORD WINAPI other_thread(void* ready) {
    g_other = make();
    SetEvent(ready);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}

static int g_calls;
static void CALLBACK answered(HWND w, UINT msg, ULONG_PTR data, LRESULT result) {
    ++g_calls;
    printf("callback: %s window, message %u, data %u, result %d\n", w == g_other ? "other" : "own", msg - WM_USER,
           static_cast<unsigned>(data), static_cast<int>(result));
}

int main() {
    HWND own = make();
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, other_thread, ready, 0, nullptr);
    WaitForSingleObject(ready, INFINITE);

    printf("send: %d\n", static_cast<int>(SendMessageW(g_other, WM_USER, 2, 3)));
    printf("sent by another thread: %d\n", static_cast<int>(SendMessageW(g_other, WM_USER + 1, 0, 0)));

    HANDLE go = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    printf("answered early: %d\n", static_cast<int>(SendMessageW(g_other, WM_USER + 3, reinterpret_cast<WPARAM>(go), 0)));
    SetEvent(go);
    printf("and then: %d\n", static_cast<int>(SendMessageW(g_other, WM_USER, 1, 1)));

    SendMessageCallbackW(own, WM_USER, 4, 5, answered, 1);
    printf("own window: %d calls\n", g_calls);
    SendMessageCallbackW(g_other, WM_USER, 6, 7, answered, 2);
    SendMessageCallbackW(g_other, WM_USER + 1, 0, 0, answered, 3);
    Sleep(100);
    printf("before looking for messages: %d calls\n", g_calls);
    for (int i = 0; i < 100 && g_calls < 3; ++i) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(10);
    }
    printf("after: %d calls\n", g_calls);

    // A thread that does nothing but wait for messages is fine; one that never comes back is hung.
    DWORD_PTR result = 0;
    Sleep(5500);
    printf("idle: %s\n", IsHungAppWindow(g_other) ? "hung" : "not hung");
    // Messages that are sent go before posted ones: wait until it is at work.
    PostMessageW(g_other, WM_USER + 4, reinterpret_cast<WPARAM>(go), 0);
    WaitForSingleObject(go, 5000);
    const ULONGLONG start = GetTickCount64();
    const LRESULT sent = SendMessageTimeoutW(g_other, WM_USER, 1, 1, SMTO_ABORTIFHUNG, 60000, &result);
    const DWORD error = sent ? 0 : GetLastError();
    const ULONGLONG took = GetTickCount64() - start;
    printf("busy: %s, sent %d, error %lu, %s\n", IsHungAppWindow(g_other) ? "hung" : "not hung", static_cast<int>(sent), error,
           took > 4000 && took < 8000 ? "given up in time" : "at the wrong time");
    printf("later: %d", static_cast<int>(SendMessageW(g_other, WM_USER, 2, 2)));
    printf(", %s\n", IsHungAppWindow(g_other) ? "hung" : "not hung");

    PostMessageW(g_other, WM_USER + 2, 0, 0);
    printf("thread ended: %s\n", WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0 ? "yes" : "no");
}
