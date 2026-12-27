// What is different for x64 programs, which run with the translator that comes with Windows: exceptions and their registers,
// code made at run time, other threads' registers, functions the kernel calls, and children of the other kind. Always built for x64.
#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

static bool in_program(uint64_t at) { return at - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) < 0x100000; }

static LONG CALLBACK handler(EXCEPTION_POINTERS *e) {
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    CONTEXT &c = *e->ContextRecord;
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        printf("read of 8: address %llx, in the program %d\n", (unsigned long long)e->ExceptionRecord->ExceptionInformation[1], in_program(c.Rip));
        c.Rip += 2, c.Rax = 1234;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_BREAKPOINT) {
        printf("breakpoint: in the program %d\n", in_program(c.Rip));
        c.Rip += 1;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == 0xE1234567) return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

struct Said {
    const char *what;
    ~Said() { printf("unwound: %s\n", what); }
};
static __attribute__((noinline)) void throws(int depth) {
    Said s{depth ? "outer" : "inner"};
    if (depth) throws(depth - 1);
    else throw 42;
}

static volatile bool g_stop;
static volatile LONG64 g_count;
static DWORD WINAPI turns(void *) {
    while (!g_stop) g_count = g_count + 1;
    return 3;
}
static BOOL CALLBACK monitor(HMONITOR, HDC, LPRECT r, LPARAM p) {
    *reinterpret_cast<int *>(p) += r->right > r->left;
    return TRUE;
}

static DWORD WINAPI nothing(void *) { return 0; }
static size_t committed() {
    size_t sum = 0;
    MEMORY_BASIC_INFORMATION m;
    for (char *at = nullptr; VirtualQuery(at, &m, sizeof m); at = static_cast<char *>(m.BaseAddress) + m.RegionSize)
        if (m.State == MEM_COMMIT && m.Type == MEM_PRIVATE) sum += m.RegionSize;
    return sum;
}

int main(int count, char **) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    int id[4];
    __cpuid(id, 1);
    USHORT machine = 1, native = 1;
    IsWow64Process2(GetCurrentProcess(), &machine, &native);
    printf("sse4.2 %d, process %x on %x, %s\n", id[2] >> 20 & 1, machine, native, getenv("PROCESSOR_ARCHITECTURE"));
    if (count > 1) return 5;

    AddVectoredExceptionHandler(1, handler);
    RaiseException(0xE1234567, 0, 0, nullptr);
    printf("raised, and went on\n");
    uint64_t rax = 0;
    __asm__ volatile("movl $8, %%ecx; .byte 0x8b, 0x01; movq %%rax, %0" : "=r"(rax)::"rax", "rcx");  // mov eax, [rcx]
    printf("went on with %llu\n", (unsigned long long)rax);
    __asm__ volatile("int3");
    try {
        throws(1);
    } catch (int n) {
        printf("caught %d\n", n);
    }

    auto *code = static_cast<uint8_t *>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    const uint8_t twice[] = {0x8D, 0x04, 0x4A, 0xC3};  // lea eax, [rdx + rcx * 2]; ret
    memcpy(code, twice, sizeof twice);
    auto *made = reinterpret_cast<int (*)(int, int)>(code);
    printf("made code: %d\n", made(20, 2));
    code[2] = 0x8A;  // rcx * 4
    FlushInstructionCache(GetCurrentProcess(), code, 4);
    printf("changed code: %d\n", made(20, 2));

    // Values at addresses that are not aligned, across two cache lines too.
    alignas(64) static uint8_t bytes[128];
    bool right = true;
    for (int at = 0; at < 100; at++) {
        *reinterpret_cast<volatile uint64_t *>(bytes + at) = 0x1122334455667788ull + at;
        right &= *reinterpret_cast<volatile uint64_t *>(bytes + at) == 0x1122334455667788ull + at;
        auto *v = reinterpret_cast<LONG64 *>(bytes + at);
        _InterlockedIncrement64(v);
        right &= *v == 0x1122334455667789ll + at;
        right &= _InterlockedCompareExchange64(v, 15, 1) == 0x1122334455667789ll + at && *v == 0x1122334455667789ll + at;
        right &= _InterlockedCompareExchange64(v, 15, 0x1122334455667789ll + at) == 0x1122334455667789ll + at && *v == 15;
        right &= _InterlockedExchangeAdd(reinterpret_cast<LONG *>(v), -5) == 15 && *v == 10;
        bool zero, sign;  // the flags are those of the result
        __asm__ volatile("lock andq $5, %0" : "+m"(*v), "=@ccz"(zero));
        right &= zero && *v == 0;
        __asm__ volatile("lock orq $-16, %0" : "+m"(*v), "=@ccz"(zero), "=@ccs"(sign));
        right &= !zero && sign && *v == -16;
        __asm__ volatile("lock xorw $-16, %0" : "+m"(*reinterpret_cast<short *>(v)), "=@ccz"(zero));
        right &= zero && *v == -65536;
        right &= _InterlockedExchange64(v, 77) == -65536 && *v == 77;
        if (!right) { printf("wrong at %d\n", at); break; }
    }
    printf("unaligned: %d\n", right);

    HANDLE t = CreateThread(nullptr, 0, turns, nullptr, 0, nullptr);
    while (!g_count) Sleep(1);
    int inside = 0;
    for (int i = 0; i < 20; i++) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        SuspendThread(t);
        if (GetThreadContext(t, &c) && in_program(c.Rip)) inside++;
        else fprintf(stderr, "rip %llx, last error %lu\n", (unsigned long long)c.Rip, GetLastError());
        ResumeThread(t);
    }
    g_stop = true;
    printf("registers of a running thread: %d of 20 in the program, ended %lu\n", inside, WaitForSingleObject(t, 5000));

    // Each thread has memory for the translator too, which has to go with it.
    const size_t before = committed();
    for (int i = 0; i < 400; i++) {
        HANDLE n = CreateThread(nullptr, 0, nothing, nullptr, 0, nullptr);
        WaitForSingleObject(n, 5000);
        CloseHandle(n);
    }
    Sleep(200);
    const size_t after = committed();
    printf("400 threads leave less than 16 MB: %d\n", after < before + (16 << 20));

    int monitors = 0;
    EnumDisplayMonitors(nullptr, nullptr, monitor, reinterpret_cast<LPARAM>(&monitors));
    printf("called back: %d\n", monitors);
    return 0;
}
