#include <algorithm>
#include <asm/sigcontext.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <semaphore.h>
#include <vector>
#include <unordered_map>

#include "debug.hpp"
#include "console.hpp"
#include "image.hpp"
#include "spawn.hpp"
#include "ke.hpp"
#include "log.hpp"
#include "syscall.hpp"
#include "vm.hpp"
#include "win32k/session.hpp"

extern "C" [[noreturn]] void pn_enter(const uint64_t* regs);

namespace pn {

thread_local Thread* t_self = nullptr;
NtdllEntry g_ntdll;

static std::shared_ptr<Process> g_process = std::make_shared<Process>();
Process& process() { return *g_process; }
std::shared_ptr<Process> process_ref() { return g_process; }

static std::vector<std::pair<u64, u64>> g_host_text;  // executable host ranges

static bool host_pc(u64 pc) {
    for (auto& [a, b] : g_host_text)
        if (pc >= a && pc < b) return true;
    return false;
}

// ---- register state -------------------------------------------------------------------

static fpsimd_context* fpsimd_of(ucontext_t* uc) {
    auto* p = reinterpret_cast<u8*>(uc->uc_mcontext.__reserved);
    auto* end = p + sizeof(uc->uc_mcontext.__reserved);
    while (p + sizeof(_aarch64_ctx) <= end) {
        auto* h = reinterpret_cast<_aarch64_ctx*>(p);
        if (!h->magic || !h->size) return nullptr;
        if (h->magic == FPSIMD_MAGIC) return reinterpret_cast<fpsimd_context*>(h);
        p += h->size;
    }
    return nullptr;
}

static u64 fault_esr(ucontext_t* uc) {
    auto* p = reinterpret_cast<u8*>(uc->uc_mcontext.__reserved);
    auto* end = p + sizeof(uc->uc_mcontext.__reserved);
    while (p + sizeof(_aarch64_ctx) <= end) {
        auto* h = reinterpret_cast<_aarch64_ctx*>(p);
        if (!h->magic || !h->size) return 0;
        if (h->magic == ESR_MAGIC) return reinterpret_cast<esr_context*>(h)->esr;
        p += h->size;
    }
    return 0;
}

void context_from_uc(const ucontext_t* ucc, Context& c) {
    auto* uc = const_cast<ucontext_t*>(ucc);
    std::memset(&c, 0, sizeof(c));
    c.ContextFlags = CONTEXT_FULL;
    c.Cpsr = static_cast<u32>(uc->uc_mcontext.pstate);
    for (int i = 0; i < 31; ++i) c.X[i] = uc->uc_mcontext.regs[i];
    c.Sp = uc->uc_mcontext.sp;
    c.Pc = uc->uc_mcontext.pc;
    if (auto* f = fpsimd_of(uc)) {
        std::memcpy(c.V, f->vregs, sizeof(c.V));
        c.Fpcr = f->fpcr;
        c.Fpsr = f->fpsr;
    }
}

void context_to_uc(const Context& c, ucontext_t* uc) {
    u32 fl = c.ContextFlags;
    if ((fl & CONTEXT_INTEGER) == CONTEXT_INTEGER)
        for (int i = 0; i < 29; ++i) uc->uc_mcontext.regs[i] = c.X[i];
    if ((fl & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        uc->uc_mcontext.regs[29] = c.X[29];
        uc->uc_mcontext.regs[30] = c.X[30];
        uc->uc_mcontext.sp = c.Sp;
        uc->uc_mcontext.pc = c.Pc;
        // Only the condition flags come from user mode.
        uc->uc_mcontext.pstate = (uc->uc_mcontext.pstate & ~0xF0000000ull) | (c.Cpsr & 0xF0000000u);
    }
    if ((fl & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT) {
        if (auto* f = fpsimd_of(uc)) {
            std::memcpy(f->vregs, c.V, sizeof(c.V));
            f->fpcr = c.Fpcr;
            f->fpsr = c.Fpsr;
        }
    }
}

// ---- host x18 -----------------------------------------------------------------------------

// Windows keeps the TEB in x18. The kernel is built with x18 reserved, but libc may be
// built with a shadow call stack that uses it, so host code entered from Windows code
// gets its own x18 area. The signal return restores the Windows value.
static thread_local u64 t_fallback_scs[256];
#define ENTER_HOST()                                                          \
    do {                                                                      \
        u64* scs_ = t_self ? t_self->host_scs : t_fallback_scs;               \
        asm volatile("mov x18, %0" ::"r"(scs_) : "memory");                   \
    } while (0)

// ---- exceptions ---------------------------------------------------------------------------

void raise_exception(ucontext_t* uc, const ExceptionRecord& rec) {
    Context ctx;
    context_from_uc(uc, ctx);
    u64 sp = align_down(ctx.Sp - 0x450, 16);
    if (!AddressSpace::get().writable(sp, 0x450)) {
        logf("[exception] %08x at %llx: no room on the stack, terminating", rec.ExceptionCode,
             (unsigned long long)rec.ExceptionAddress);
        exit_process(rec.ExceptionCode);
    }
    std::memcpy(gp<void>(sp), &ctx, sizeof(ctx));
    *gp<u64>(sp + 0x390) = ctx.Sp;  // machine frame
    *gp<u64>(sp + 0x398) = ctx.Pc;
    std::memcpy(gp<void>(sp + 0x3B0), &rec, sizeof(rec));
    uc->uc_mcontext.sp = sp;
    uc->uc_mcontext.pc = g_ntdll.KiUserExceptionDispatcher;
}

bool deliver_apc(ucontext_t* uc, u32 status_for_x0) {
    Thread* th = t_self;
    if (!th) return false;
    Apc apc;
    {
        std::lock_guard lk(wait_mutex());
        if (th->apcs.empty()) return false;
        apc = th->apcs.front();
        th->apcs.pop_front();
    }
    Context ctx;
    context_from_uc(uc, ctx);
    ctx.X[0] = status_for_x0;
    u64 sp = align_down(ctx.Sp - (0x30 + sizeof(Context)), 16);
    std::memset(gp<void>(sp), 0, 0x30);
    *gp<u64>(sp + 0x00) = apc.routine;
    *gp<u64>(sp + 0x08) = apc.arg1;
    *gp<u64>(sp + 0x10) = apc.arg2;
    *gp<u64>(sp + 0x18) = apc.arg3;
    *gp<u32>(sp + 0x20) = 1;  // the context resumes with alerts tested again
    std::memcpy(gp<void>(sp + 0x30), &ctx, sizeof(ctx));
    uc->uc_mcontext.sp = sp;
    uc->uc_mcontext.pc = g_ntdll.KiUserApcDispatcher;
    return true;
}

static void dump_and_die(const char* what, siginfo_t* si, ucontext_t* uc) {
    auto& m = uc->uc_mcontext;
    logf("[crash] %s in %s code: addr=%llx pc=%llx lr=%llx sp=%llx x18=%llx", what,
         host_pc(m.pc) ? "kernel" : "Windows", (unsigned long long)si->si_addr, (unsigned long long)m.pc,
         (unsigned long long)m.regs[30], (unsigned long long)m.sp, (unsigned long long)m.regs[18]);
    for (int i = 0; i < 30; i += 4)
        logf("  x%-2d %016llx %016llx %016llx %016llx", i, (unsigned long long)m.regs[i],
             (unsigned long long)m.regs[i + 1], (unsigned long long)(i + 2 < 31 ? m.regs[i + 2] : 0),
             (unsigned long long)(i + 3 < 31 ? m.regs[i + 3] : 0));
    _exit(128 + si->si_signo);
}

void dump_state(ucontext_t* uc, u64 addr) {
    MemInfo mi;
    if (addr && AddressSpace::get().query(addr, mi))
        logf("  memory at %llx: base %llx alloc %llx size %llx state %x protect %x type %x",
             (unsigned long long)addr, (unsigned long long)mi.BaseAddress,
             (unsigned long long)mi.AllocationBase, (unsigned long long)mi.RegionSize, mi.State,
             mi.Protect, mi.Type);
    auto& m = uc->uc_mcontext;
    u64 mask = AddressSpace::get().limit() - 1;
    u64 fp = m.regs[29];
    std::string bt;
    for (int k = 0; k < 32 && fp && AddressSpace::get().readable(fp, 16); ++k) {
        char b[24];
        std::snprintf(b, sizeof(b), " %llx", (unsigned long long)(*gp<u64>(fp + 8) & mask));
        bt += b;
        fp = *gp<u64>(fp);
    }
    logf("  backtrace: lr=%llx%s", (unsigned long long)(m.regs[30] & mask), bt.c_str());
    for (int r = 0; r < 31; r += 4)
        logf("  x%-2d %016llx %016llx %016llx %016llx", r, (unsigned long long)m.regs[r],
             (unsigned long long)m.regs[r + 1], (unsigned long long)(r + 2 < 31 ? m.regs[r + 2] : 0),
             (unsigned long long)(r + 3 < 31 ? m.regs[r + 3] : 0));
    // At -vv, the memory x0, x1, x19 and x20 point at (often the object being worked on).
    if (g_verbose >= 2)
        for (int n : {0, 1, 19, 20}) {
            if (!AddressSpace::get().readable(m.regs[n], 0x100)) continue;
            for (u64 o = 0; o < (n == 19 ? 0x100 : 0x40); o += 0x20) {
                const u32* q = gp<u32>(m.regs[n] + o);
                logf("  [x%d+%02llx] %08x %08x %08x %08x %08x %08x %08x %08x", n, (unsigned long long)o, q[0], q[1], q[2],
                     q[3], q[4], q[5], q[6], q[7]);
            }
        }
}

// Windows lets user mode read a few system registers Linux keeps to the kernel. MRS is
// 1101 0101 0011 op0(1) op1(3) CRn(4) CRm(4) op2(3) Rt(5).
static bool emulate_sysreg(ucontext_t* uc) {
    u64 pc = uc->uc_mcontext.pc;
    if (!AddressSpace::get().readable(pc, 4)) return false;
    u32 insn = *gp<u32>(pc);
    if ((insn & 0xFFF00000) != 0xD5300000) return false;  // MRS
    u32 sysreg = (insn >> 5) & 0x7FFF;  // op0:op1:CRn:CRm:op2 without the top op0 bit
    u32 rt = insn & 0x1F;
    u64 value;
    switch (sysreg) {
        case 0x5CE8:  // PMCCNTR_EL0 (S3_3_C9_C13_0): the cycle counter; the virtual count stands in
            asm volatile("mrs %0, cntvct_el0" : "=r"(value));
            break;
        case 0x5CF0:  // PMUSERENR_EL0 (S3_3_C9_C14_0)
        case 0x5CE9:  // PMXEVTYPER_EL0
        case 0x5CEA:  // PMXEVCNTR_EL0
            value = 0;
            break;
        default:
            return false;
    }
    if (rt != 31) uc->uc_mcontext.regs[rt] = value;
    uc->uc_mcontext.pc = pc + 4;
    return true;
}

static void on_fault(int sig, siginfo_t* si, void* ucv) {
    ENTER_HOST();
    auto* uc = static_cast<ucontext_t*>(ucv);
    u64 pc = uc->uc_mcontext.pc;
    if (host_pc(pc) || !g_ntdll.KiUserExceptionDispatcher) dump_and_die(strsignal(sig), si, uc);
    if (sig == SIGILL && emulate_sysreg(uc)) return;

    ExceptionRecord rec{};
    rec.ExceptionAddress = pc;
    u64 addr = reinterpret_cast<u64>(si->si_addr);
    switch (sig) {
        case SIGSEGV:
        case SIGBUS: {
            if (sig == SIGSEGV && AddressSpace::get().clear_guard(addr)) {
                rec.ExceptionCode = st::GUARD_PAGE_VIOLATION;
            } else if (sig == SIGBUS && si->si_code == BUS_ADRALN) {
                rec.ExceptionCode = st::DATATYPE_MISALIGNMENT;
            } else {
                rec.ExceptionCode = st::ACCESS_VIOLATION;
            }
            u64 esr = fault_esr(uc);
            u64 kind = addr == pc ? 8 : ((esr >> 6) & 1);  // execute, write, read
            rec.NumberParameters = 2;
            rec.ExceptionInformation[0] = kind;
            rec.ExceptionInformation[1] = addr;
            if (g_verbose >= 1)
                logf("[exception] access violation (%s %llx) at pc=%llx", kind == 1 ? "write" : kind == 8 ? "execute" : "read",
                     (unsigned long long)addr, (unsigned long long)pc);
            if (g_verbose >= 2) dump_state(uc, addr);
            break;
        }
        case SIGILL:
            rec.ExceptionCode = st::ILLEGAL_INSTRUCTION;
            break;
        case SIGFPE:
            rec.ExceptionCode = st::INTEGER_DIVIDE_BY_ZERO;
            break;
        case SIGTRAP: {
            if (debug_breakpoint(uc)) return;
            u32 insn = *gp<u32>(pc);
            u32 imm = (insn & 0xFFE0001F) == 0xD4200000 ? (insn >> 5) & 0xFFFF : 0;
            if (imm == 0xF003) {  // __fastfail(code in x0)
                logf("[fastfail] code %llu at pc=%llx on thread %d", (unsigned long long)uc->uc_mcontext.regs[0],
                     (unsigned long long)pc, (int)gettid());
                dump_state(uc, 0);
                exit_process(0xC0000409);
            }
            if (imm == 0xF004) {
                rec.ExceptionCode = st::INTEGER_DIVIDE_BY_ZERO;
                uc->uc_mcontext.pc += 4;
            } else if (imm == 0xF002) {
                rec.ExceptionCode = 0xC0000420;  // STATUS_ASSERTION_FAILURE
            } else {
                rec.ExceptionCode = st::BREAKPOINT;
                rec.NumberParameters = 1;
            }
            if (g_verbose >= 1) logf("[exception] brk #0x%x at pc=%llx", imm, (unsigned long long)pc);
            break;
        }
    }
    raise_exception(uc, rec);
}

// ---- user-mode callbacks ------------------------------------------------------------------

struct Thread::Callout {
    sigjmp_buf back;
    std::vector<u8> out;
    NTSTATUS status = 0;
};

constexpr size_t kAltStack = 512 * 1024;

static void set_signal_stack(void* p) {
    stack_t ss{};
    ss.ss_sp = p;
    ss.ss_size = kAltStack;
    ss.ss_flags = SS_AUTODISARM;
    if (sigaltstack(&ss, nullptr) != 0) fatal("sigaltstack: %s", strerror(errno));
}

NTSTATUS user_callback(Call& c, u32 api, const void* in, u32 len, std::vector<u8>* out) {
    Thread* th = c.th;
    if (!th || !g_ntdll.KiUserCallbackDispatcher) return st::NOT_SUPPORTED;
    size_t depth = th->callouts.size();
    if (depth >= 64) return st::STACK_OVERFLOW;
    // Signals land on the stack for the next depth while the callback runs. The handler
    // that is running now was entered with its stack disarmed (SS_AUTODISARM), which is
    // what lets us register another; its sigreturn brings its own back.
    while (th->callout_stacks.size() <= depth) {
        void* p = mmap(nullptr, kAltStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return st::NO_MEMORY;
        th->callout_stacks.push_back(p);
    }
    u64 sp = align_down(c.sp() - 0x100 - align_up(len, 16), 16);
    if (!AddressSpace::get().writable(sp, 0x100 + len)) return st::STACK_OVERFLOW;
    u64 buf = sp + 0x20;
    if (len) std::memcpy(gp<void>(buf), in, len);
    *gp<u64>(sp) = buf;      // KiUserCallbackDispatcher reads InputBuffer, InputLength, ApiNumber
    *gp<u32>(sp + 8) = len;
    *gp<u32>(sp + 12) = api;

    Thread::Callout co;
    th->callouts.push_back(&co);
    u32 locked = win32k::user_unlock_all();  // user code runs without the user lock
    if (sigsetjmp(co.back, 1) == 0) {
        set_signal_stack(th->callout_stacks[depth]);
        u64 regs[33] = {};
        regs[18] = th->teb;
        regs[29] = c.x(29);
        regs[31] = sp;
        regs[32] = g_ntdll.KiUserCallbackDispatcher;
        pn_enter(regs);
    }
    ENTER_HOST();
    win32k::user_relock(locked);
    th->callouts.pop_back();
    if (out) *out = std::move(co.out);
    return co.status;
}

// The return address of a guest_call: hands x0 back through NtCallbackReturn.
static u64 guest_return_stub() {
    static u64 stub = [] {
        u64 svc = pe_export(g_ntdll.base, "NtCallbackReturn");
        if (!svc) fatal("ntdll has no NtCallbackReturn");
        u64 base = 0, size = kPage;
        auto& as = AddressSpace::get();
        if (!nt_success(as.allocate(base, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)))
            fatal("no memory for the guest call stub");
        u32* p = gp<u32>(base);
        p[0] = 0xF81F0FE0;  // str x0, [sp, #-16]!
        p[1] = 0x910003E0;  // mov x0, sp
        p[2] = 0xD2800101;  // mov x1, #8
        p[3] = 0xD2800002;  // mov x2, #0
        p[4] = *gp<u32>(svc);  // svc #NtCallbackReturn
        p[5] = 0xD4200000;  // brk #0
        u32 old = 0;
        as.protect(base, size, PAGE_EXECUTE_READ, old);
        __builtin___clear_cache(gp<char>(base), gp<char>(base + 24));
        return base;
    }();
    return stub;
}

u64 guest_call(Call& c, u64 fn, std::initializer_list<u64> args) {
    Thread* th = c.th;
    if (!th || !fn) return 0;
    size_t depth = th->callouts.size();
    if (depth >= 64) return 0;
    while (th->callout_stacks.size() <= depth) {
        void* p = mmap(nullptr, kAltStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return 0;
        th->callout_stacks.push_back(p);
    }
    u64 sp = align_down(c.sp() - 0x100, 16);
    u64 ret = guest_return_stub();
    Thread::Callout co;
    th->callouts.push_back(&co);
    u32 locked = win32k::user_unlock_all();  // user code runs without the user lock
    if (sigsetjmp(co.back, 1) == 0) {
        set_signal_stack(th->callout_stacks[depth]);
        u64 regs[33] = {};
        int i = 0;
        for (u64 a : args) if (i < 8) regs[i++] = a;
        regs[18] = th->teb;
        regs[29] = c.x(29);
        regs[30] = ret;
        regs[31] = sp;
        regs[32] = fn;
        pn_enter(regs);
    }
    ENTER_HOST();
    win32k::user_relock(locked);
    th->callouts.pop_back();
    u64 r = 0;
    if (co.out.size() >= 8) std::memcpy(&r, co.out.data(), 8);
    return r;
}

NTSYS(NtCallbackReturn) {
    Thread* th = c.th;
    if (!th || th->callouts.empty()) return st::NO_CALLBACK_ACTIVE;
    Thread::Callout* co = th->callouts.back();
    u64 p = c.arg(0);
    u32 n = c.arg32(1);
    co->status = static_cast<NTSTATUS>(c.arg32(2));
    if (p && n && AddressSpace::get().readable(p, n)) co->out.assign(gp<u8>(p), gp<u8>(p) + n);
    siglongjmp(co->back, 1);
}

extern "C" char __executable_start;

// Where this thread is in the kernel's own code, as offsets for llvm-symbolizer. Sent by a
// thread that waits too long for a lock this one holds.
// Runs in a signal handler, on a thread that may hold any lock: it takes none and allocates nothing.
void log_own_stack(ucontext_t* uc) {
    char out[26 * 18];
    int n = 0;
    auto add = [&](u64 a) {
        a = (a & 0xFFFFFFFFFFull) - (reinterpret_cast<u64>(&__executable_start) & 0xFFFFFFFFFFull);
        n += std::snprintf(out + n, sizeof out - n, " %llx", static_cast<unsigned long long>(a));
    };
    add(uc->uc_mcontext.pc);
    add(uc->uc_mcontext.regs[30]);
    u64 fp = uc->uc_mcontext.regs[29];
    for (int i = 0; i < 24 && fp && !(fp & 7); ++i) {
        u64 frame[2];
        iovec to{frame, sizeof frame}, from{reinterpret_cast<void*>(fp), sizeof frame};
        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != static_cast<ssize_t>(sizeof frame)) break;
        add(frame[1]);
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
    logf("[session] thread %d is at%s", gettid(), out);
}

// ---- the end of the process ---------------------------------------------------------------

static std::atomic<int> g_stop_seen{0};
static bool stopped() {
    u64 by = process().exiting.load(std::memory_order_relaxed);
    return by && t_self && t_self->tid != by;
}
[[noreturn]] static void park() {
    for (;;) pause();
}

void stop_other_threads() {
    u64 none = 0;
    if (!process().exiting.compare_exchange_strong(none, t_self->tid) && none != t_self->tid) park();
    int asked = 0;
    auto all = live_threads();
    for (auto& th : all)
        if (th.get() != t_self && !th->remote && syscall(SYS_tkill, static_cast<pid_t>(th->tid / 8), SIGUSR1) == 0) ++asked;
    for (int i = 0; i < 200 && g_stop_seen.load() < asked; ++i) usleep(500);
    for (auto& th : all) {
        if (th.get() == t_self || th->remote) continue;
        ke::thread_ended(th->tid);
        std::lock_guard lk(wait_mutex());
        th->exit_status = process().exit_status;
        th->exited = true;
        wake_waiters();
    }
}

static void on_sigsys(int, siginfo_t* si, void* ucv) {
    ENTER_HOST();
    auto* uc = static_cast<ucontext_t*>(ucv);
    u64 pc = uc->uc_mcontext.pc;
    u32 insn = *gp<u32>(pc - 4);
    if ((insn & 0xFFE0001F) != 0xD4000001) dump_and_die("unexpected system call", si, uc);
    Call c{uc, t_self};
    dispatch_syscall((insn >> 5) & 0xFFFF, c);
    if (stopped()) park();
}

static void on_stop(int, siginfo_t*, void* ucv) {
    ENTER_HOST();
    bool in_program = !host_pc(static_cast<ucontext_t*>(ucv)->uc_mcontext.pc);
    g_stop_seen.fetch_add(1);
    if (in_program && stopped()) park();
}

// ---- seccomp ------------------------------------------------------------------------------

static void install_seccomp() {
    FILE* f = std::fopen("/proc/self/maps", "re");
    if (!f) fatal("cannot read /proc/self/maps");
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long a, b;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &a, &b, perms) == 3 && perms[2] == 'x') g_host_text.emplace_back(a, b);
    }
    std::fclose(f);

    // Split ranges so each lies within one 4 GiB window; BPF compares 32 bits at a time.
    std::vector<std::pair<u64, u64>> parts;
    for (auto [a, b] : g_host_text) {
        while (a < b) {
            u64 win_end = (a | 0xFFFFFFFFull) + 1;
            u64 e = std::min(b, win_end);
            parts.emplace_back(a, e);
            a = e;
        }
    }
    constexpr u32 kIpLo = offsetof(seccomp_data, instruction_pointer);
    constexpr u32 kIpHi = kIpLo + 4;
    std::vector<sock_filter> prog;
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)));
    prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0));
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS));
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    for (auto [a, e] : parts) {
        u32 hi = static_cast<u32>(a >> 32);
        u32 lo = static_cast<u32>(a);
        u32 last = static_cast<u32>(e - 1);
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, hi, 0, 5));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpLo));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, lo, 0, 2));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, last, 1, 0));
        prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    }
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP));

    sock_fprog fp{static_cast<unsigned short>(prog.size()), prog.data()};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) fatal("PR_SET_NO_NEW_PRIVS failed");
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &fp) != 0) fatal("seccomp filter rejected: %s", strerror(errno));
    PN_INFO("[trap] seccomp active: %zu host code ranges pass, every other svc traps", g_host_text.size());
}

void trap_init() {
    struct sigaction sa{};
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = on_sigsys;
    sigaction(SIGSYS, &sa, nullptr);
    sa.sa_sigaction = on_fault;
    sa.sa_sigaction = [](int, siginfo_t*, void* uc) { log_own_stack(static_cast<ucontext_t*>(uc)); };
    sigaction(SIGUSR2, &sa, nullptr);
    sa.sa_sigaction = on_stop;
    sa.sa_flags |= SA_RESTART;
    sigaction(SIGUSR1, &sa, nullptr);
    sa.sa_flags &= ~SA_RESTART;
    sa.sa_sigaction = on_fault;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE}) sigaction(s, &sa, nullptr);
    install_seccomp();
}

void trap_thread_init(Thread* th) {
    void* p = mmap(nullptr, kAltStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) fatal("no memory for a signal stack");
    set_signal_stack(p);
    th->altstack = p;
    sigset_t all;
    sigemptyset(&all);
    pthread_sigmask(SIG_SETMASK, &all, nullptr);
}

// ---- threads -----------------------------------------------------------------------------

static std::mutex g_threads_mu;
static std::unordered_map<u64, std::weak_ptr<Thread>> g_threads;

void register_thread(const std::shared_ptr<Thread>& th) {
    std::lock_guard lk(g_threads_mu);
    g_threads[th->tid] = th;
}

void unregister_thread(Thread* th) {
    std::lock_guard lk(g_threads_mu);
    g_threads.erase(th->tid);
}

std::shared_ptr<Thread> find_thread(u64 tid) {
    std::lock_guard lk(g_threads_mu);
    auto it = g_threads.find(tid);
    return it == g_threads.end() ? nullptr : it->second.lock();
}

std::vector<std::shared_ptr<Thread>> live_threads() {
    std::vector<std::shared_ptr<Thread>> out;
    {
        std::lock_guard lk(g_threads_mu);
        for (auto& [tid, w] : g_threads)
            if (auto t = w.lock()) out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a->tid < b->tid; });
    return out;
}

size_t live_thread_count() {
    std::lock_guard lk(g_threads_mu);
    return g_threads.size();
}

u64 next_client_id() {
    static std::atomic<u64> next{0x100};
    return next.fetch_add(4);
}

[[noreturn]] void run_initial_thread(Thread* th, const Context& ctx) {
    t_self = th;
    trap_thread_init(th);
    // The thread starts in LdrInitializeThunk with a CONTEXT on its stack that NtContinue
    // later resumes at RtlUserThreadStart.
    u64 sp = align_down(ctx.Sp - sizeof(Context), 16);
    std::memcpy(gp<void>(sp), &ctx, sizeof(Context));
    if (sigsetjmp(th->exit_jmp, 1) == 0) {
        u64 regs[33] = {};
        regs[0] = sp;
        regs[1] = g_ntdll.base;  // LdrInitializeThunk(Context, NtdllBase)
        regs[18] = th->teb;
        regs[31] = sp;
        regs[32] = g_ntdll.LdrInitializeThunk;
        pn_enter(regs);
    }
    // NtTerminateThread jumped back here.
    if (th->win32) win32k::thread_gone(static_cast<u32>(th->tid));
    unregister_thread(th);
    ke::thread_ended(th->tid);
    {
        std::lock_guard lk(wait_mutex());
        th->exited = true;
        wake_waiters();
    }
    // Linux shows a process whose main thread has ended as dead, though the rest of it lives on:
    // that thread stays, asleep.
    bool main_thread = gettid() == getpid();
    if (main_thread) {
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, nullptr);
    }
    stack_t ss{};
    ss.ss_flags = SS_DISABLE;
    sigaltstack(&ss, nullptr);
    munmap(th->altstack, kAltStack);
    for (void* s : th->callout_stacks) munmap(s, kAltStack);
    u64 b = th->stack_alloc, z = 0;
    if (b) AddressSpace::get().free(b, z, MEM_RELEASE);
    while (main_thread) pause();
    pthread_exit(nullptr);
}

void exit_current_thread(u32 status) {
    Thread* th = t_self;
    if (!th) exit_process(status);
    th->exit_status = status;
    siglongjmp(th->exit_jmp, 1);
}

void exit_process(u32 status) {
    if (t_self) stop_other_threads();
    {
        std::lock_guard lk(wait_mutex());
        process().exit_status = status;
        wake_waiters();
    }
    PN_INFO("[process] exit status 0x%x", status);
    win32k::process_gone(static_cast<u32>(getpid()) * 8);
    ke::detach(status);
    console_shutdown();
    child_report_exit(status);
    _exit(static_cast<int>(status & 0xFF ? status & 0xFF : (status ? 1 : 0)));
}

namespace {
struct StartInfo {
    std::shared_ptr<Thread> th;
    Context ctx;
    sem_t started;
    bool suspended;
};
}  // namespace

static void* host_thread_main(void* p) {
    auto* si = static_cast<StartInfo*>(p);
    std::shared_ptr<Thread> th = si->th;
    Context ctx = si->ctx;
    bool suspended = si->suspended;
    // Thread ids come from the host thread id, so they are unique across processes.
    th->tid = static_cast<u64>(gettid()) * 8 + 4;
    *gp<u64>(th->teb + 0x48) = th->tid;   // ClientId.UniqueThread
    *gp<u64>(th->teb + 0x7E0) = th->tid;  // RealClientId.UniqueThread
    register_thread(th);
    sem_post(&si->started);
    if (suspended) {
        std::unique_lock lk(wait_mutex());
        wait_cv().wait(lk, [&] { return th->suspend_count == 0 || th->exited; });
    }
    run_initial_thread(th.get(), ctx);
}

NTSTATUS create_thread(u64 start, u64 param, bool suspended, u64 reserve, u64 commit, std::shared_ptr<Thread>& out) {
    auto th = std::make_shared<Thread>();
    th->start = start;
    th->param = param;
    th->suspend_count = suspended ? 1 : 0;
    NTSTATUS s = setup_thread_memory(th.get(), reserve, commit);
    if (!nt_success(s)) return s;
    StartInfo si;
    si.th = th;
    std::memset(&si.ctx, 0, sizeof(Context));
    si.ctx.ContextFlags = CONTEXT_FULL;
    si.ctx.Pc = g_ntdll.RtlUserThreadStart;
    si.ctx.X[0] = start;
    si.ctx.X[1] = param;
    si.ctx.X[18] = th->teb;
    si.ctx.Sp = th->stack_base;
    si.ctx.Fpcr = 0;
    si.suspended = suspended;
    sem_init(&si.started, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t t;
    int rc = pthread_create(&t, &attr, host_thread_main, &si);
    pthread_attr_destroy(&attr);
    if (rc != 0) return st::INSUFFICIENT_RESOURCES;
    sem_wait(&si.started);
    sem_destroy(&si.started);
    out = th;
    return st::SUCCESS;
}

}  // namespace pn
