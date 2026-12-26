// What programs ask of the display: a thread's request, a request object's, and that they end with the thread, the handle
// and the process. CallNtPowerInformation tells what the session needs together.
#include <windows.h>
#include <powrprof.h>

#include <cstdio>
#include <cstring>

static void state(const char* when) {
    ULONG now = 99;
    const LONG s = CallNtPowerInformation(SystemExecutionState, nullptr, 0, &now, sizeof now);
    printf("%s: %s%s%s\n", when, s ? "error" : now ? "" : "nothing", now & ES_SYSTEM_REQUIRED ? "system " : "", now & ES_DISPLAY_REQUIRED ? "display" : "");
}

static DWORD WINAPI brief(void*) {
    SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
    state("in a thread");
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1) {  // the other process: ends without saying so
        SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
        state("another process");
        TerminateProcess(GetCurrentProcess(), 0);
    }
    state("at first");
    printf("before %lx\n", SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED));
    state("a video plays");
    printf("before %lx\n", SetThreadExecutionState(ES_CONTINUOUS));
    state("it stopped");
    printf("not allowed: %lx\n", SetThreadExecutionState(0x100));

    HANDLE t = CreateThread(nullptr, 0, brief, nullptr, 0, nullptr);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    Sleep(100);
    state("after the thread");

    wchar_t why[] = L"a test";
    REASON_CONTEXT reason{};
    reason.Version = POWER_REQUEST_CONTEXT_VERSION;
    reason.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    reason.Reason.SimpleReasonString = why;
    HANDLE r = PowerCreateRequest(&reason);
    printf("request %s\n", r && r != INVALID_HANDLE_VALUE ? "ok" : "failed");
    state("made");
    printf("set %d %d\n", PowerSetRequest(r, PowerRequestDisplayRequired), PowerSetRequest(r, PowerRequestDisplayRequired));
    state("set twice");
    printf("cleared %d\n", PowerClearRequest(r, PowerRequestDisplayRequired));
    state("cleared once");
    printf("cleared %d\n", PowerClearRequest(r, PowerRequestDisplayRequired));
    state("cleared twice");
    PowerSetRequest(r, PowerRequestDisplayRequired);
    state("set again");
    CloseHandle(r);
    state("closed");

    char self[MAX_PATH + 8];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    strcat(self, " other");
    STARTUPINFOA si{sizeof si};
    PROCESS_INFORMATION pi{};
    fflush(stdout);
    if (!CreateProcessA(nullptr, self, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return printf("no process\n"), 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    for (int i = 0; i < 40; i++) {  // the session looks for processes that died now and then
        ULONG now = 0;
        CallNtPowerInformation(SystemExecutionState, nullptr, 0, &now, sizeof now);
        if (!now) break;
        Sleep(100);
    }
    state("after the process");
    return 0;
}
