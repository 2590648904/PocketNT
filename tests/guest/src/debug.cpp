// Tests for user-mode debugging support (Dbgk / Debug Object subsystem).
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <cstdio>
#include <cstdint>

typedef LONG NTSTATUS;
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#define STATUS_PORT_NOT_SET ((NTSTATUS)0xC0000353L)
#define DBG_CONTINUE ((NTSTATUS)0x00010002L)

typedef struct _CLIENT_ID {
    HANDLE UniqueProcess;
    HANDLE UniqueThread;
} CLIENT_ID;

enum DBG_STATE {
    DbgIdle = 0,
    DbgReplyPending = 1,
    DbgCreateThread = 2,
    DbgCreateProcess = 3,
    DbgExitThread = 4,
    DbgExitProcess = 5,
    DbgException = 6,
    DbgBreakpoint = 7,
    DbgSingleStep = 8,
    DbgLoadDll = 9,
    DbgUnloadDll = 10
};

typedef struct _DBGUI_WAIT_STATE_CHANGE {
    DBG_STATE NewState;
    ULONG Pad;
    CLIENT_ID AppClientId;
    union {
        struct {
            EXCEPTION_RECORD ExceptionRecord;
            ULONG FirstChance;
        } Exception;
        struct {
            HANDLE HandleToThread;
            struct {
                ULONG SubSystemKey;
                PVOID StartAddress;
            } NewThread;
        } CreateThread;
        struct {
            HANDLE HandleToProcess;
            HANDLE HandleToThread;
            struct {
                ULONG SubSystemKey;
                HANDLE FileHandle;
                PVOID BaseOfImage;
                ULONG DebugInfoFileOffset;
                ULONG DebugInfoSize;
                struct {
                    ULONG SubSystemKey;
                    PVOID StartAddress;
                } InitialThread;
            } NewProcess;
        } CreateProcessInfo;
        struct {
            ULONG ExitStatus;
        } ExitThread;
        struct {
            ULONG ExitStatus;
        } ExitProcess;
        struct {
            HANDLE FileHandle;
            PVOID BaseOfDll;
            ULONG DebugInfoFileOffset;
            ULONG DebugInfoSize;
            PVOID NamePointer;
        } LoadDll;
        struct {
            PVOID BaseOfDll;
        } UnloadDll;
    } StateInfo;
} DBGUI_WAIT_STATE_CHANGE, *PDBGUI_WAIT_STATE_CHANGE;

typedef NTSTATUS(NTAPI* pfnNtCreateDebugObject)(PHANDLE, ACCESS_MASK, PVOID, ULONG);
typedef NTSTATUS(NTAPI* pfnNtSetInformationDebugObject)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS(NTAPI* pfnNtQueryInformationProcess)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS(NTAPI* pfnNtDebugActiveProcess)(HANDLE, HANDLE);
typedef NTSTATUS(NTAPI* pfnNtRemoveProcessDebug)(HANDLE, HANDLE);
typedef NTSTATUS(NTAPI* pfnNtWaitForDebugEvent)(HANDLE, BOOLEAN, PLARGE_INTEGER, PDBGUI_WAIT_STATE_CHANGE);
typedef NTSTATUS(NTAPI* pfnNtDebugContinue)(HANDLE, PCLIENT_ID, NTSTATUS);

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);

    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) {
        printf("failed to get ntdll\n");
        return 1;
    }

    auto NtCreateDebugObject = (pfnNtCreateDebugObject)GetProcAddress(hNtdll, "NtCreateDebugObject");
    auto NtSetInformationDebugObject = (pfnNtSetInformationDebugObject)GetProcAddress(hNtdll, "NtSetInformationDebugObject");
    auto NtQueryInformationProcess = (pfnNtQueryInformationProcess)GetProcAddress(hNtdll, "NtQueryInformationProcess");
    auto NtDebugActiveProcess = (pfnNtDebugActiveProcess)GetProcAddress(hNtdll, "NtDebugActiveProcess");
    auto NtRemoveProcessDebug = (pfnNtRemoveProcessDebug)GetProcAddress(hNtdll, "NtRemoveProcessDebug");
    auto NtWaitForDebugEvent = (pfnNtWaitForDebugEvent)GetProcAddress(hNtdll, "NtWaitForDebugEvent");
    auto NtDebugContinue = (pfnNtDebugContinue)GetProcAddress(hNtdll, "NtDebugContinue");

    if (!NtCreateDebugObject || !NtSetInformationDebugObject || !NtQueryInformationProcess ||
        !NtDebugActiveProcess || !NtRemoveProcessDebug || !NtWaitForDebugEvent || !NtDebugContinue) {
        printf("missing debug syscall exports\n");
        return 1;
    }

    // 1. Query initial process debug information (not debugged)
    ULONG_PTR debug_port = 1234;
    ULONG ret_len = 0;
    NTSTATUS s = NtQueryInformationProcess(GetCurrentProcess(), 7 /*ProcessDebugPort*/, &debug_port, sizeof(debug_port), &ret_len);
    printf("initial debug port: status %lx, val %llx\n", (unsigned long)s, (unsigned long long)debug_port);

    ULONG debug_flags = 1234;
    s = NtQueryInformationProcess(GetCurrentProcess(), 0x1F /*ProcessDebugFlags*/, &debug_flags, sizeof(debug_flags), &ret_len);
    printf("initial debug flags: status %lx, val %lx\n", (unsigned long)s, (unsigned long)debug_flags);

    HANDLE debug_obj_handle = (HANDLE)1234;
    s = NtQueryInformationProcess(GetCurrentProcess(), 0x1E /*ProcessDebugObjectHandle*/, &debug_obj_handle, sizeof(debug_obj_handle), &ret_len);
    printf("initial debug obj handle: status %lx\n", (unsigned long)s);

    // 2. Create Debug Object
    HANDLE hDebug = nullptr;
    s = NtCreateDebugObject(&hDebug, 0x1F000F /*DEBUG_ALL_ACCESS*/, nullptr, 0 /*no flags*/);
    printf("create debug object: status %lx, valid %d\n", (unsigned long)s, hDebug != nullptr);

    // 3. Set Information Debug Object (KillProcessOnExit)
    ULONG kill_on_exit = 1;
    s = NtSetInformationDebugObject(hDebug, 1 /*DebugObjectKillProcessOnExit*/, &kill_on_exit, sizeof(kill_on_exit), nullptr);
    printf("set kill on exit: status %lx\n", (unsigned long)s);

    // 4. Test debugging active process: Attach to self (or verify port/flags update)
    s = NtDebugActiveProcess(GetCurrentProcess(), hDebug);
    printf("debug active process: status %lx\n", (unsigned long)s);

    // Query debug info while attached
    debug_port = 0;
    s = NtQueryInformationProcess(GetCurrentProcess(), 7 /*ProcessDebugPort*/, &debug_port, sizeof(debug_port), &ret_len);
    printf("attached debug port: status %lx, is_port_set %d\n", (unsigned long)s, debug_port == (ULONG_PTR)-1);

    debug_flags = 1;
    s = NtQueryInformationProcess(GetCurrentProcess(), 0x1F /*ProcessDebugFlags*/, &debug_flags, sizeof(debug_flags), &ret_len);
    printf("attached debug flags: status %lx, val %lx\n", (unsigned long)s, (unsigned long)debug_flags);

    debug_obj_handle = nullptr;
    s = NtQueryInformationProcess(GetCurrentProcess(), 0x1E /*ProcessDebugObjectHandle*/, &debug_obj_handle, sizeof(debug_obj_handle), &ret_len);
    printf("attached debug obj handle: status %lx, valid %d\n", (unsigned long)s, debug_obj_handle != nullptr);

    // 5. Consume initial attach events from queue
    LARGE_INTEGER timeout;
    timeout.QuadPart = 0; // poll without blocking
    DBGUI_WAIT_STATE_CHANGE state_change{};
    int event_count = 0;
    bool saw_create_process = false;
    bool saw_load_dll = false;

    while (true) {
        s = NtWaitForDebugEvent(hDebug, TRUE, &timeout, &state_change);
        if (s != STATUS_SUCCESS) break;
        event_count++;
        if (state_change.NewState == DbgCreateProcess) saw_create_process = true;
        if (state_change.NewState == DbgLoadDll) saw_load_dll = true;
        NtDebugContinue(hDebug, &state_change.AppClientId, DBG_CONTINUE);
    }
    printf("attach events: count %d, saw_proc %d, saw_dll %d\n", event_count > 0, saw_create_process, saw_load_dll);

    // 6. Detach debug object
    s = NtRemoveProcessDebug(GetCurrentProcess(), hDebug);
    printf("remove process debug: status %lx\n", (unsigned long)s);

    // Query debug info after detach
    debug_port = 1234;
    s = NtQueryInformationProcess(GetCurrentProcess(), 7 /*ProcessDebugPort*/, &debug_port, sizeof(debug_port), &ret_len);
    printf("detached debug port: status %lx, val %llx\n", (unsigned long)s, (unsigned long long)debug_port);

    CloseHandle(hDebug);
    printf("debug tests: completed successfully\n");
    return 0;
}
