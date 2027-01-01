#include "debug.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "../boot.hpp"
#include "../fs.hpp"
#include "../log.hpp"
#include "../object.hpp"
#include "../syscall.hpp"
#include "../thread.hpp"
#include "../vm.hpp"

namespace pn {

namespace {

std::mutex g_dbg_obj_mu;
std::unordered_map<u64, std::weak_ptr<DebugObject>> g_dbg_objects;

std::mutex g_modules_mu;
std::vector<MappedModule> g_modules;

struct DebugWaiter {
    u64 tid = 0;
    std::shared_ptr<std::mutex> mu;
    std::shared_ptr<std::condition_variable> cv;
    bool done = false;
    NTSTATUS status = 0;
};

std::mutex g_waiters_mu;
std::unordered_map<u64, std::shared_ptr<DebugWaiter>> g_waiters;

void register_waiter(const std::shared_ptr<DebugWaiter>& w) {
    std::lock_guard lk(g_waiters_mu);
    g_waiters[w->tid] = w;
}

void unregister_waiter(u64 tid) {
    std::lock_guard lk(g_waiters_mu);
    g_waiters.erase(tid);
}

void wake_waiter(u64 tid, NTSTATUS status) {
    std::shared_ptr<DebugWaiter> w;
    {
        std::lock_guard lk(g_waiters_mu);
        auto it = g_waiters.find(tid);
        if (it != g_waiters.end()) w = it->second;
    }
    if (w) {
        std::lock_guard lk(*w->mu);
        w->status = status;
        w->done = true;
        w->cv->notify_all();
    }
}

void wake_all_waiters(NTSTATUS status) {
    std::vector<std::shared_ptr<DebugWaiter>> all;
    {
        std::lock_guard lk(g_waiters_mu);
        for (auto& [_, w] : g_waiters) all.push_back(w);
    }
    for (auto& w : all) {
        std::lock_guard lk(*w->mu);
        w->status = status;
        w->done = true;
        w->cv->notify_all();
    }
}

}  // namespace

u64 open_debugger_file(const std::u16string& nt_path) {
    if (nt_path.empty()) return 0;
    ResolvedPath rp;
    if (!nt_success(resolve_nt_path(nt_path, rp)) || !rp.exists) return 0;
    int fd = ::open(rp.host.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    auto f = std::make_shared<File>();
    f->fd = fd;
    f->dev = Device::Disk;
    f->host_path = rp.host;
    f->nt_path = nt_path;
    f->access = 0x1200A9;
    return handles().insert(f, 0x1200A9);  // FILE_GENERIC_READ | FILE_EXECUTE (ProcessImageFileMapping)
}

DebugObject::DebugObject(u32 f) : Object(ObjType::DebugObject), flags(f) {
    static std::atomic<u64> s_id{1};
    id = s_id.fetch_add(1);
    kill_on_close = (f & DEBUG_KILL_ON_CLOSE) != 0;
}

DebugObject::~DebugObject() {
    {
        std::lock_guard lk(g_dbg_obj_mu);
        g_dbg_objects.erase(id);
    }
    std::unordered_set<u64> pids;
    {
        std::lock_guard lk(mu);
        pids = attached_pids;
    }
    for (u64 pid : pids) {
        if (kill_on_close) {
            if (auto p = ke::open_process(pid)) {
                if (p->remote && p->host_pid > 0) ::kill(p->host_pid, SIGKILL);
                else if (pid == process().pid) exit_process(0xC0000354);
            }
        } else {
            if (auto p = ke::open_process(pid)) {
                if (p->cell) {
                    p->cell->debug_host_pid = 0;
                    p->cell->debug_object_id = 0;
                    p->cell->debug_flags = 1;
                }
                if (p->remote && p->host_pid > 0) {
                    ke::Message in, out;
                    in.op = RpcOp::DebugDetach;
                    ke::call(p->host_pid, in, out);
                }
            }
        }
    }
}

bool DebugObject::signaled(Thread*) const {
    std::lock_guard lk(mu);
    return !events.empty();
}

std::shared_ptr<DebugObject> find_debug_object_by_id(u64 id) {
    if (!id) return nullptr;
    std::lock_guard lk(g_dbg_obj_mu);
    auto it = g_dbg_objects.find(id);
    if (it != g_dbg_objects.end()) return it->second.lock();
    return nullptr;
}

void record_module_load(const std::u16string& path, u64 base, u64 size, u64 entry) {
    std::lock_guard lk(g_modules_mu);
    for (auto& m : g_modules) {
        if (m.base == base) {
            m.path = path;
            m.size = size;
            m.entry_point = entry;
            return;
        }
    }
    g_modules.push_back({path, base, size, entry});
}

bool record_module_unload(u64 base) {
    std::lock_guard lk(g_modules_mu);
    return std::erase_if(g_modules, [&](const MappedModule& m) { return m.base == base; }) > 0;
}

std::vector<MappedModule> get_mapped_modules() {
    std::lock_guard lk(g_modules_mu);
    return g_modules;
}

bool is_process_debugged() {
    auto& p = process();
    if (p.debug_port) return true;
    if (p.cell && p.cell->debug_host_pid != 0) return true;
    if (p.debug_host_pid != 0) return true;
    return false;
}

static bool post_event_and_wait(DbgState state, u64 a4, u64 a5, const std::string& data, ucontext_t* uc, NTSTATUS& continue_status) {
    auto& p = process();
    int dbg_host = p.cell ? p.cell->debug_host_pid : p.debug_host_pid;
    u64 dbg_obj_id = p.cell ? p.cell->debug_object_id : p.debug_object_id;
    if (!dbg_host && p.debug_port) dbg_host = getpid();
    if (!dbg_host) return false;

    auto waiter = std::make_shared<DebugWaiter>();
    waiter->tid = t_self ? t_self->tid : 0;
    waiter->mu = std::make_shared<std::mutex>();
    waiter->cv = std::make_shared<std::condition_variable>();
    register_waiter(waiter);

    if (t_self) {
        std::lock_guard lk(wait_mutex());
        t_self->halted = uc;
    }

    bool ok = false;
    if (dbg_host == getpid()) {
        auto dbg = find_debug_object_by_id(dbg_obj_id);
        if (dbg) {
            auto ev = std::make_shared<DebugEvent>();
            ev->state = state;
            ev->process_id = p.pid;
            ev->thread_id = t_self ? t_self->tid : 0;
            ev->client_id = {p.pid, ev->thread_id};
            ev->remote_host_pid = 0;
            ev->mu = waiter->mu;
            ev->cv = waiter->cv;
            ev->state_change.NewState = state;
            ev->state_change.AppClientId = ev->client_id;
            if (state == DbgState::Exception || state == DbgState::Breakpoint || state == DbgState::SingleStep) {
                if (data.size() >= sizeof(ExceptionRecord)) {
                    std::memcpy(&ev->state_change.StateInfo.Exception.ExceptionRecord, data.data(), sizeof(ExceptionRecord));
                }
                ev->state_change.StateInfo.Exception.FirstChance = static_cast<u32>(a4);
            } else if (state == DbgState::CreateProcess) {
                ev->state_change.StateInfo.CreateProcessInfo.HandleToProcess = kCurrentProcess;
                ev->state_change.StateInfo.CreateProcessInfo.HandleToThread = kCurrentThread;
                std::u16string path;
                if (!data.empty()) path.assign(reinterpret_cast<const char16_t*>(data.data()), data.size() / 2);
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.FileHandle = open_debugger_file(path);
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.BaseOfImage = a4;
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.InitialThread.StartAddress = a5;
            } else if (state == DbgState::CreateThread) {
                ev->state_change.StateInfo.CreateThread.HandleToThread = kCurrentThread;
                ev->state_change.StateInfo.CreateThread.NewThread.StartAddress = a5;
            } else if (state == DbgState::LoadDll) {
                std::u16string path;
                if (!data.empty()) path.assign(reinterpret_cast<const char16_t*>(data.data()), data.size() / 2);
                ev->state_change.StateInfo.LoadDll.FileHandle = open_debugger_file(path);
                ev->state_change.StateInfo.LoadDll.BaseOfDll = a4;
                ev->state_change.StateInfo.LoadDll.NamePointer = 0;
            } else if (state == DbgState::UnloadDll) {
                ev->state_change.StateInfo.UnloadDll.BaseOfDll = a4;
            } else if (state == DbgState::ExitThread) {
                ev->state_change.StateInfo.ExitThread.ExitStatus = static_cast<u32>(a4);
            } else if (state == DbgState::ExitProcess) {
                ev->state_change.StateInfo.ExitProcess.ExitStatus = static_cast<u32>(a4);
            }
            {
                std::lock_guard lk(dbg->mu);
                dbg->events.push_back(ev);
                dbg->cv.notify_one();
            }
            {
                std::lock_guard wlk(wait_mutex());
                wake_object(*dbg);
                wake_waiters();
            }
            ok = true;
        }
    } else {
        ke::Message in, out;
        in.op = RpcOp::DebugPostEvent;
        in.a[0] = dbg_obj_id;
        in.a[1] = static_cast<u64>(state);
        in.a[2] = p.pid;
        in.a[3] = t_self ? t_self->tid : 0;
        in.a[4] = a4;
        in.a[5] = a5;
        in.data = data;
        ok = ke::call(dbg_host, in, out) && nt_success(out.status);
    }

    if (!ok) {
        if (t_self) {
            std::lock_guard lk(wait_mutex());
            t_self->halted = nullptr;
        }
        unregister_waiter(waiter->tid);
        return false;
    }

    {
        std::unique_lock lk(*waiter->mu);
        while (!waiter->done) waiter->cv->wait(lk);
        continue_status = waiter->status;
    }

    if (t_self) {
        std::lock_guard lk(wait_mutex());
        t_self->halted = nullptr;
        if (t_self->set_context && uc) {
            context_to_uc(*t_self->set_context, uc);
            t_self->set_context.reset();
        }
    }
    unregister_waiter(waiter->tid);
    return true;
}

bool debug_notify_exception(ucontext_t* uc, const ExceptionRecord& rec, bool first_chance) {
    if (!is_process_debugged()) return false;
    DbgState st = DbgState::Exception;
    if (rec.ExceptionCode == st::BREAKPOINT) st = DbgState::Breakpoint;
    else if (rec.ExceptionCode == st::SINGLE_STEP) st = DbgState::SingleStep;

    std::string data(reinterpret_cast<const char*>(&rec), sizeof(rec));
    NTSTATUS cont = 0;
    if (!post_event_and_wait(st, first_chance ? 1 : 0, rec.ExceptionAddress, data, uc, cont)) return false;

    if (cont == DBG_CONTINUE) return true;  // handled
    if (cont == DBG_TERMINATE_THREAD) exit_current_thread(rec.ExceptionCode);
    if (cont == DBG_TERMINATE_PROCESS) exit_process(rec.ExceptionCode);
    return false;  // not handled, proceed to KiUserExceptionDispatcher
}

void debug_notify_process_create(const std::u16string& path, u64 base, u64 entry) {
    if (!is_process_debugged()) return;
    std::string data(reinterpret_cast<const char*>(path.data()), path.size() * sizeof(char16_t));
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::CreateProcess, base, entry, data, nullptr, cont);
    if (cont == DBG_TERMINATE_PROCESS) exit_process(0);
}

void debug_notify_thread_create(u64 start) {
    if (!is_process_debugged()) return;
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::CreateThread, t_self ? t_self->teb : 0, start, "", nullptr, cont);
    if (cont == DBG_TERMINATE_THREAD) exit_current_thread(0);
    if (cont == DBG_TERMINATE_PROCESS) exit_process(0);
}

void debug_notify_thread_exit(u32 status) {
    if (!is_process_debugged()) return;
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::ExitThread, status, 0, "", nullptr, cont);
}

void debug_notify_module_load(const std::u16string& path, u64 base, u64 size, u64 entry) {
    record_module_load(path, base, size, entry);
    if (!is_process_debugged()) return;
    std::string data(reinterpret_cast<const char*>(path.data()), path.size() * sizeof(char16_t));
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::LoadDll, base, entry, data, nullptr, cont);
    if (cont == DBG_TERMINATE_PROCESS) exit_process(0);
}

void debug_notify_module_unload(u64 base) {
    if (!record_module_unload(base)) return;
    if (!is_process_debugged()) return;
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::UnloadDll, base, 0, "", nullptr, cont);
    if (cont == DBG_TERMINATE_PROCESS) exit_process(0);
}

void debug_notify_process_exit(u32 status) {
    if (!is_process_debugged()) return;
    NTSTATUS cont = 0;
    post_event_and_wait(DbgState::ExitProcess, status, 0, "", nullptr, cont);
}

void handle_debug_rpc(const ke::Message& q, ke::Message& a) {
    switch (q.op) {
        case RpcOp::SuspendThread: {
            u64 tid = q.a[0];
            auto th = find_thread(tid);
            if (!th) {
                a.status = st::INVALID_HANDLE;
                break;
            }
            u32 prev = 0;
            a.status = suspend_thread(*th, prev);
            a.a[0] = prev;
            break;
        }
        case RpcOp::ResumeThread: {
            u64 tid = q.a[0];
            if (tid == process().main_tid && child_wake_resume()) {
                a.a[0] = 1;
                a.status = st::SUCCESS;
                break;
            }
            auto th = find_thread(tid);
            if (!th) {
                a.status = st::INVALID_HANDLE;
                break;
            }
            u32 prev = 0;
            a.status = resume_thread(*th, prev);
            a.a[0] = prev;
            break;
        }
        case RpcOp::GetContextThread: {
            u64 tid = q.a[0];
            auto th = find_thread(tid);
            if (!th) {
                a.status = st::INVALID_HANDLE;
                break;
            }
            Context ctx{};
            ctx.ContextFlags = static_cast<u32>(q.a[1]);
            a.status = thread_context(*th, ctx);
            if (nt_success(a.status)) {
                a.data.assign(reinterpret_cast<const char*>(&ctx), sizeof(ctx));
            }
            break;
        }
        case RpcOp::SetContextThread: {
            u64 tid = q.a[0];
            auto th = find_thread(tid);
            if (!th || q.data.size() < sizeof(Context)) {
                a.status = st::INVALID_PARAMETER;
                break;
            }
            Context ctx{};
            std::memcpy(&ctx, q.data.data(), sizeof(ctx));
            a.status = set_thread_context(*th, ctx);
            break;
        }
        case RpcOp::SuspendProcess: {
            for (auto& th : live_threads()) {
                u32 prev = 0;
                suspend_thread(*th, prev);
            }
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::ResumeProcess: {
            child_wake_resume();
            for (auto& th : live_threads()) {
                u32 prev = 0;
                resume_thread(*th, prev);
            }
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugPostEvent: {
            u64 obj_id = q.a[0];
            auto dbg = find_debug_object_by_id(obj_id);
            if (!dbg) {
                a.status = st::INVALID_HANDLE;
                break;
            }
            DbgState state = static_cast<DbgState>(q.a[1]);
            u64 pid = q.a[2];
            u64 tid = q.a[3];

            auto ev = std::make_shared<DebugEvent>();
            ev->state = state;
            ev->process_id = pid;
            ev->thread_id = tid;
            ev->client_id = {pid, tid};
            ev->remote_host_pid = static_cast<int>(pid / 8);
            ev->state_change.NewState = state;
            ev->state_change.AppClientId = ev->client_id;

            if (state == DbgState::CreateProcess) {
                auto proc = ke::open_process(pid);
                u64 hProc = proc ? handles().insert(proc, 0x1FFFFF) : 0;
                auto th = open_thread(pid, tid);
                u64 hTh = th ? handles().insert(th, 0x1FFFFF) : 0;
                std::u16string path;
                if (!q.data.empty()) path.assign(reinterpret_cast<const char16_t*>(q.data.data()), q.data.size() / 2);
                u64 hFile = open_debugger_file(path);
                ev->state_change.StateInfo.CreateProcessInfo.HandleToProcess = hProc;
                ev->state_change.StateInfo.CreateProcessInfo.HandleToThread = hTh;
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.FileHandle = hFile;
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.BaseOfImage = q.a[4];
                ev->state_change.StateInfo.CreateProcessInfo.NewProcess.InitialThread.StartAddress = q.a[5];
            } else if (state == DbgState::CreateThread) {
                auto th = open_thread(pid, tid);
                if (th && q.a[4]) th->teb = q.a[4];
                u64 hTh = th ? handles().insert(th, 0x1FFFFF) : 0;
                ev->state_change.StateInfo.CreateThread.HandleToThread = hTh;
                ev->state_change.StateInfo.CreateThread.NewThread.StartAddress = q.a[5];
            } else if (state == DbgState::LoadDll) {
                std::u16string path;
                if (!q.data.empty()) path.assign(reinterpret_cast<const char16_t*>(q.data.data()), q.data.size() / 2);
                u64 hFile = open_debugger_file(path);
                ev->state_change.StateInfo.LoadDll.FileHandle = hFile;
                ev->state_change.StateInfo.LoadDll.BaseOfDll = q.a[4];
                ev->state_change.StateInfo.LoadDll.NamePointer = 0;
            } else if (state == DbgState::UnloadDll) {
                ev->state_change.StateInfo.UnloadDll.BaseOfDll = q.a[4];
            } else if (state == DbgState::ExitThread) {
                ev->state_change.StateInfo.ExitThread.ExitStatus = static_cast<u32>(q.a[4]);
            } else if (state == DbgState::ExitProcess) {
                ev->state_change.StateInfo.ExitProcess.ExitStatus = static_cast<u32>(q.a[4]);
            } else if (state == DbgState::Exception || state == DbgState::Breakpoint || state == DbgState::SingleStep) {
                if (q.data.size() >= sizeof(ExceptionRecord)) {
                    std::memcpy(&ev->state_change.StateInfo.Exception.ExceptionRecord, q.data.data(), sizeof(ExceptionRecord));
                }
                ev->state_change.StateInfo.Exception.FirstChance = static_cast<u32>(q.a[4]);
            }

            {
                std::lock_guard lk(dbg->mu);
                dbg->events.push_back(ev);
                dbg->cv.notify_one();
            }
            {
                std::lock_guard wlk(wait_mutex());
                wake_object(*dbg);
                wake_waiters();
            }
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugContinue: {
            u64 tid = q.a[1];
            NTSTATUS status = static_cast<NTSTATUS>(q.a[2]);
            wake_waiter(tid, status);
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugAttach: {
            auto& p = process();
            p.debug_host_pid = static_cast<int>(q.a[0]);
            p.debug_object_id = q.a[1];
            p.debug_flags = 0;
            if (p.cell) {
                p.cell->debug_host_pid = p.debug_host_pid;
                p.cell->debug_object_id = p.debug_object_id;
                p.cell->debug_flags = 0;
            }
            if (p.peb) *gp<u8>(p.peb + 2) = 1;
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugDetach: {
            auto& p = process();
            p.debug_host_pid = 0;
            p.debug_object_id = 0;
            p.debug_flags = 1;
            if (p.cell) {
                p.cell->debug_host_pid = 0;
                p.cell->debug_object_id = 0;
                p.cell->debug_flags = 1;
            }
            if (p.peb) *gp<u8>(p.peb + 2) = 0;
            wake_all_waiters(DBG_CONTINUE);
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugGetModules: {
            auto mods = get_mapped_modules();
            // Format: count (u32), then for each: base(u64), size(u64), entry(u64), path_chars(u32), path_data(chars)
            u32 count = static_cast<u32>(mods.size());
            a.data.append(reinterpret_cast<const char*>(&count), 4);
            for (auto& m : mods) {
                a.data.append(reinterpret_cast<const char*>(&m.base), 8);
                a.data.append(reinterpret_cast<const char*>(&m.size), 8);
                a.data.append(reinterpret_cast<const char*>(&m.entry_point), 8);
                u32 chars = static_cast<u32>(m.path.size());
                a.data.append(reinterpret_cast<const char*>(&chars), 4);
                if (chars) a.data.append(reinterpret_cast<const char*>(m.path.data()), chars * 2);
            }
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::DebugGetThreads: {
            auto threads = live_threads();
            u32 count = static_cast<u32>(threads.size());
            a.data.append(reinterpret_cast<const char*>(&count), 4);
            for (auto& th : threads) {
                u64 tid = th->tid;
                u64 start = th->start;
                u64 teb = th->teb;
                a.data.append(reinterpret_cast<const char*>(&tid), 8);
                a.data.append(reinterpret_cast<const char*>(&start), 8);
                a.data.append(reinterpret_cast<const char*>(&teb), 8);
            }
            a.status = st::SUCCESS;
            break;
        }
        case RpcOp::FlushInstructionCache: {
            u64 addr = q.a[0];
            u64 len = q.a[1];
            if (addr && len && AddressSpace::get().readable(addr, len)) {
                __builtin___clear_cache(gp<char>(addr), gp<char>(addr + len));
            }
            a.status = st::SUCCESS;
            break;
        }
        default: a.status = st::NOT_IMPLEMENTED; break;
    }
}

// ---- Syscalls -------------------------------------------------------------------------------

NTSYS(NtCreateDebugObject) {
    u64 handle_out = c.arg(0);
    u32 access = c.arg32(1);
    u32 flags = c.arg32(3);
    if (!handle_out || !AddressSpace::get().writable(handle_out, 8)) return st::ACCESS_VIOLATION;

    auto dbg = std::make_shared<DebugObject>(flags);
    {
        std::lock_guard lk(g_dbg_obj_mu);
        g_dbg_objects[dbg->id] = dbg;
    }
    u64 h = handles().insert(dbg, access ? access : 0x1FFFFF, handle_attributes(c.arg(2)));
    put_word(handle_out, h);
    return st::SUCCESS;
}

NTSYS(NtSetInformationDebugObject) {
    u64 h = c.arg(0);
    u32 cls = c.arg32(1);
    u64 buf = c.arg(2);
    u32 len = c.arg32(3);
    u64 ret = c.arg(4);

    NTSTATUS s;
    auto dbg = ref_as<DebugObject>(h, ObjType::DebugObject, s);
    if (!dbg) return s;

    // DebugObjectKillProcessOnExitInformation = 1
    if (cls != 1) return st::INVALID_INFO_CLASS;
    if (len < 4) return st::INFO_LENGTH_MISMATCH;
    if (!AddressSpace::get().readable(buf, 4)) return st::ACCESS_VIOLATION;

    u32 val = *gp<u32>(buf);
    dbg->kill_on_close = (val & 1) != 0;
    if (ret && AddressSpace::get().writable(ret, 4)) *gp<u32>(ret) = 4;
    return st::SUCCESS;
}

NTSYS(NtDebugActiveProcess) {
    u64 proc_handle = c.arg(0);
    u64 dbg_handle = c.arg(1);

    NTSTATUS s;
    auto dbg = ref_as<DebugObject>(dbg_handle, ObjType::DebugObject, s);
    if (!dbg) return s;

    std::shared_ptr<Process> p;
    if (proc_handle == kCurrentProcess) {
        p = process_ref();
    } else {
        p = ref_as<Process>(proc_handle, ObjType::Process, s);
        if (!p) return s;
    }

    if (p->cell && p->cell->debug_host_pid != 0) {
        if (::kill(p->cell->debug_host_pid, 0) == 0) {
            PN_INFO("[debug] NtDebugActiveProcess(pid=%llu): already debugged by host %d",
                    (unsigned long long)p->pid, p->cell->debug_host_pid);
            return 0xC0000048;  // STATUS_PORT_ALREADY_SET
        }
        p->cell->debug_host_pid = 0;
        p->cell->debug_object_id = 0;
        p->cell->debug_flags = 1;
    }

    int target_host_pid = p->remote ? p->host_pid : getpid();
    if (p->cell) {
        p->cell->debug_host_pid = getpid();
        p->cell->debug_object_id = dbg->id;
        p->cell->debug_flags = 0;
    }
    p->debug_host_pid = getpid();
    p->debug_object_id = dbg->id;
    p->debug_flags = 0;
    p->debug_port = dbg;
    if (p->peb) {
        u8 b = 1;
        if (p->remote) remote_copy(*p, p->peb + 2, reinterpret_cast<u64>(&b), 1, 0, true);
        else *gp<u8>(p->peb + 2) = 1;
    }

    {
        std::lock_guard lk(dbg->mu);
        dbg->attached_pids.insert(p->pid);
    }

    if (p->remote && target_host_pid != getpid()) {
        ke::Message in, out;
        in.op = RpcOp::DebugAttach;
        in.a[0] = static_cast<u64>(getpid());
        in.a[1] = dbg->id;
        ke::call(target_host_pid, in, out);
    }

    // 1. Initial CREATE_PROCESS_DEBUG_EVENT
    auto create_proc_ev = std::make_shared<DebugEvent>();
    create_proc_ev->state = DbgState::CreateProcess;
    create_proc_ev->process_id = p->pid;
    create_proc_ev->thread_id = p->main_tid;
    create_proc_ev->client_id = {p->pid, p->main_tid};
    create_proc_ev->state_change.NewState = DbgState::CreateProcess;
    create_proc_ev->state_change.AppClientId = create_proc_ev->client_id;
    create_proc_ev->state_change.StateInfo.CreateProcessInfo.HandleToProcess = handles().insert(p, 0x1FFFFF);
    auto main_th = open_thread(p->pid, p->main_tid);
    create_proc_ev->state_change.StateInfo.CreateProcessInfo.HandleToThread = main_th ? handles().insert(main_th, 0x1FFFFF) : 0;
    create_proc_ev->state_change.StateInfo.CreateProcessInfo.NewProcess.FileHandle = open_debugger_file(p->image_path);
    create_proc_ev->state_change.StateInfo.CreateProcessInfo.NewProcess.BaseOfImage = p->image_base;
    create_proc_ev->state_change.StateInfo.CreateProcessInfo.NewProcess.InitialThread.StartAddress = p->image.TransferAddress;

    {
        std::lock_guard lk(dbg->mu);
        dbg->events.push_back(create_proc_ev);
    }

    // 2. Initial LOAD_DLL_DEBUG_EVENT for all loaded modules
    std::vector<MappedModule> mods;
    if (p->remote && target_host_pid != getpid()) {
        ke::Message in, out;
        in.op = RpcOp::DebugGetModules;
        if (ke::call(target_host_pid, in, out) && nt_success(out.status) && out.data.size() >= 4) {
            u32 count = *reinterpret_cast<const u32*>(out.data.data());
            size_t at = 4;
            for (u32 i = 0; i < count && at + 28 <= out.data.size(); ++i) {
                u64 base = *reinterpret_cast<const u64*>(out.data.data() + at);
                u64 size = *reinterpret_cast<const u64*>(out.data.data() + at + 8);
                u64 entry = *reinterpret_cast<const u64*>(out.data.data() + at + 16);
                u32 chars = *reinterpret_cast<const u32*>(out.data.data() + at + 24);
                at += 28;
                std::u16string path;
                if (chars && at + chars * 2 <= out.data.size()) {
                    path.assign(reinterpret_cast<const char16_t*>(out.data.data() + at), chars);
                    at += chars * 2;
                }
                mods.push_back({path, base, size, entry});
            }
        }
    } else {
        mods = get_mapped_modules();
    }

    for (auto& m : mods) {
        if (m.base == p->image_base) continue;
        auto load_ev = std::make_shared<DebugEvent>();
        load_ev->state = DbgState::LoadDll;
        load_ev->process_id = p->pid;
        load_ev->thread_id = p->main_tid;
        load_ev->client_id = {p->pid, p->main_tid};
        load_ev->state_change.NewState = DbgState::LoadDll;
        load_ev->state_change.AppClientId = load_ev->client_id;
        load_ev->state_change.StateInfo.LoadDll.BaseOfDll = m.base;
        load_ev->state_change.StateInfo.LoadDll.FileHandle = open_debugger_file(m.path);
        load_ev->state_change.StateInfo.LoadDll.NamePointer = 0;
        {
            std::lock_guard lk(dbg->mu);
            dbg->events.push_back(load_ev);
        }
    }

    // 3. Initial CREATE_THREAD_DEBUG_EVENT for all other existing threads
    std::vector<std::tuple<u64, u64, u64>> threads;  // tid, start, teb
    if (p->remote && target_host_pid != getpid()) {
        ke::Message in, out;
        in.op = RpcOp::DebugGetThreads;
        if (ke::call(target_host_pid, in, out) && nt_success(out.status) && out.data.size() >= 4) {
            u32 count = *reinterpret_cast<const u32*>(out.data.data());
            size_t at = 4;
            for (u32 i = 0; i < count && at + 24 <= out.data.size(); ++i) {
                u64 tid = *reinterpret_cast<const u64*>(out.data.data() + at);
                u64 start = *reinterpret_cast<const u64*>(out.data.data() + at + 8);
                u64 teb = *reinterpret_cast<const u64*>(out.data.data() + at + 16);
                at += 24;
                threads.push_back({tid, start, teb});
            }
        }
    } else {
        for (auto& th : live_threads()) threads.push_back({th->tid, th->start, th->teb});
    }

    for (auto& [tid, start, teb] : threads) {
        if (tid == p->main_tid) continue;
        auto th_ev = std::make_shared<DebugEvent>();
        th_ev->state = DbgState::CreateThread;
        th_ev->process_id = p->pid;
        th_ev->thread_id = tid;
        th_ev->client_id = {p->pid, tid};
        th_ev->state_change.NewState = DbgState::CreateThread;
        th_ev->state_change.AppClientId = th_ev->client_id;
        auto th = open_thread(p->pid, tid);
        if (th) th->teb = teb;
        th_ev->state_change.StateInfo.CreateThread.HandleToThread = th ? handles().insert(th, 0x1FFFFF) : 0;
        th_ev->state_change.StateInfo.CreateThread.NewThread.StartAddress = start;
        {
            std::lock_guard lk(dbg->mu);
            dbg->events.push_back(th_ev);
        }
    }

    {
        std::lock_guard wlk(wait_mutex());
        wake_object(*dbg);
        wake_waiters();
    }
    return st::SUCCESS;
}

NTSYS(NtRemoveProcessDebug) {
    u64 proc_handle = c.arg(0);
    u64 dbg_handle = c.arg(1);

    NTSTATUS s;
    auto dbg = ref_as<DebugObject>(dbg_handle, ObjType::DebugObject, s);
    if (!dbg) return s;

    std::shared_ptr<Process> p;
    if (proc_handle == kCurrentProcess) {
        p = process_ref();
    } else {
        p = ref_as<Process>(proc_handle, ObjType::Process, s);
        if (!p) return s;
    }

    int target_host_pid = p->remote ? p->host_pid : getpid();
    if (p->cell) {
        p->cell->debug_host_pid = 0;
        p->cell->debug_object_id = 0;
        p->cell->debug_flags = 1;
    }
    p->debug_host_pid = 0;
    p->debug_object_id = 0;
    p->debug_flags = 1;
    p->debug_port.reset();
    if (p->peb) {
        u8 b = 0;
        if (p->remote) remote_copy(*p, p->peb + 2, reinterpret_cast<u64>(&b), 1, 0, true);
        else *gp<u8>(p->peb + 2) = 0;
    }

    {
        std::lock_guard lk(dbg->mu);
        dbg->attached_pids.erase(p->pid);
        std::erase_if(dbg->events, [&](const std::shared_ptr<DebugEvent>& ev) { return ev->process_id == p->pid; });
        for (auto it = dbg->in_flight.begin(); it != dbg->in_flight.end();) {
            if (it->second->process_id == p->pid) {
                if (it->second->cv && it->second->mu) {
                    std::lock_guard lk2(*it->second->mu);
                    it->second->continue_status = DBG_CONTINUE;
                    it->second->continued = true;
                    it->second->cv->notify_all();
                }
                it = dbg->in_flight.erase(it);
            } else {
                ++it;
            }
        }
    }

    if (p->remote && target_host_pid != getpid()) {
        ke::Message in, out;
        in.op = RpcOp::DebugDetach;
        ke::call(target_host_pid, in, out);
    } else {
        wake_all_waiters(DBG_CONTINUE);
    }

    return st::SUCCESS;
}

NTSYS(NtWaitForDebugEvent) {
    u64 dbg_handle = c.arg(0);
    [[maybe_unused]] bool alertable = c.flag(1);
    u64 timeout_ptr = c.arg(2);
    u64 change_ptr = c.arg(3);

    if (!change_ptr || !AddressSpace::get().writable(change_ptr, sizeof(DbgUiWaitStateChange))) {
        return st::ACCESS_VIOLATION;
    }

    NTSTATUS s;
    auto dbg = ref_as<DebugObject>(dbg_handle, ObjType::DebugObject, s);
    if (!dbg) return s;

    bool has_timeout = timeout_ptr != 0;
    int64_t timeout_ms = -1;  // -1 = infinite
    if (has_timeout) {
        if (!AddressSpace::get().readable(timeout_ptr, 8)) return st::ACCESS_VIOLATION;
        int64_t t = *gp<int64_t>(timeout_ptr);
        if (t == 0) {
            timeout_ms = 0;
        } else if (t < 0) {
            // Negative value indicates relative time in 100ns units
            timeout_ms = (-t) / 10000;
            if (timeout_ms == 0 && t != 0) timeout_ms = 1;
        } else {
            // Absolute system time (100ns since 1601)
            int64_t now = static_cast<int64_t>(system_time_100ns());
            if (t <= now) timeout_ms = 0;
            else timeout_ms = (t - now) / 10000;
        }
    }

    auto deadline = timeout_ms > 0 ? std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms)
                                   : std::chrono::steady_clock::time_point{};
    std::shared_ptr<DebugEvent> ev;
    {
        std::unique_lock lk(dbg->mu);
        while (dbg->events.empty()) {
            if (c.th && ends_in_call(*c.th)) return st::THREAD_IS_TERMINATING;
            if (timeout_ms == 0) return st::TIMEOUT;
            if (timeout_ms > 0) {
                auto now = std::chrono::steady_clock::now();
                if (now >= deadline) return st::TIMEOUT;
                auto step = std::min(deadline, now + std::chrono::milliseconds(50));
                dbg->cv.wait_until(lk, step);
            } else {
                dbg->cv.wait_for(lk, std::chrono::milliseconds(50));
            }
        }
        ev = dbg->events.front();
        dbg->events.pop_front();
        dbg->in_flight[ev->client_id.UniqueThread] = ev;
    }

    std::memcpy(gp<void>(change_ptr), &ev->state_change, sizeof(DbgUiWaitStateChange));
    return st::SUCCESS;
}

NTSYS(NtDebugContinue) {
    u64 dbg_handle = c.arg(0);
    u64 cid_ptr = c.arg(1);
    NTSTATUS continue_status = static_cast<NTSTATUS>(c.arg32(2));

    if (!cid_ptr || !AddressSpace::get().readable(cid_ptr, 16)) return st::ACCESS_VIOLATION;
    u64 pid = *gp<u64>(cid_ptr);
    u64 tid = *gp<u64>(cid_ptr + 8);

    NTSTATUS s;
    auto dbg = ref_as<DebugObject>(dbg_handle, ObjType::DebugObject, s);
    if (!dbg) return s;

    std::shared_ptr<DebugEvent> ev;
    {
        std::lock_guard lk(dbg->mu);
        auto it = dbg->in_flight.find(tid);
        if (it != dbg->in_flight.end()) {
            ev = it->second;
            dbg->in_flight.erase(it);
        }
    }

    if (!ev) return st::INVALID_PARAMETER;

    if (ev->remote_host_pid && ev->remote_host_pid != getpid()) {
        ke::Message in, out;
        in.op = RpcOp::DebugContinue;
        in.a[0] = pid;
        in.a[1] = tid;
        in.a[2] = static_cast<u64>(continue_status);
        ke::call(ev->remote_host_pid, in, out);
    } else if (ev->cv && ev->mu) {
        std::lock_guard lk(*ev->mu);
        ev->continue_status = continue_status;
        ev->continued = true;
        ev->cv->notify_all();
    }

    return st::SUCCESS;
}

NTSYS(NtQueryDebugFilterState) { return 1; }  // enabled

NTSYS(NtSetDebugFilterState) { return st::SUCCESS; }

}  // namespace pn
