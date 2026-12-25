// The session host. It has no Windows code of its own: it composes the windows' surfaces
// into the frame buffer, feeds input in, and cleans up after processes that died.
//
// With a socket (--session NAME) it serves one display at a time over an abstract Unix
// stream socket, to the same user only. Everything is lines of text:
//
//   to the display:   f <width> <height> <stride> <header>   first, with the frame's descriptor
//                     d <x> <y> <width> <height>             this part of the frame is new
//                     i <x> <y> <width> <height>             where the caret is; zeros: none
//                     n <count>                              visible top-level windows
//                     p <text>                               the clipboard's text (\n, \\ escaped)
//                     a 1                                    a program records: the microphone is needed
//                     s <verb> <path or address>             Android is to open or share a file
//                     x <restart>                            the session has ended
//   from it:          input lines (input.cpp), and
//                     r<TAB>program<TAB>argument...          starts a program
//
// Without one, input comes from the file or FIFO POCKETNT_INPUT, and the frame is also
// written to the BMP file POCKETNT_SCREEN when it has changed.
#include "host.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#include "../../../driver/common/sound.hpp"
#include "../boot.hpp"
#include "../fs.hpp"
#include "../ke.hpp"
#include "../log.hpp"
#include "../nls.hpp"
#include "draw.hpp"
#include "window.hpp"

namespace pn::win32k {

Display& display() { return shared_state<Display>(SLOT_DISPLAY); }

void display_init(int w, int h) {
    u64 p = shm_alloc(u64(w) * u64(h) * 4);
    for (int y = 0; y < h; ++y) {  // a plain blue, a little darker towards the bottom
        u32 k = static_cast<u32>(y * 40 / h);
        std::fill_n(gp<u32>(p) + size_t(y) * w, w, 0x00003B6E - 0x000100 * (k / 2) - k / 2 + 0x001800);
    }
    display().background = p;
    display().dirty = Rect{0, 0, w, h};
}

namespace {

struct FrameHeader {
    u32 magic, width, height, stride;
    std::atomic<u64> frames;
};

u8* g_frame = nullptr;
i32 g_w = 0, g_h = 0;
std::atomic<int> g_client{-1};
std::mutex g_send_mu;
std::mutex g_held_mu;
std::string g_held_clip;  // from outside, before there is a desktop to put it on
std::vector<std::string> g_args;

u32* frame_pixels() { return reinterpret_cast<u32*>(g_frame + kFrameHeader); }

// Whether the Windows side has set the desktop up.
bool ready() { return session_has(SLOT_SHARED) && session_has(SLOT_WINDOWS) && session_has(SLOT_QUEUES); }

void say(const std::string& line) {
    std::lock_guard lk(g_send_mu);
    int fd = g_client.load();
    if (fd < 0) return;
    std::string s = line + "\n";
    if (::send(fd, s.data(), s.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(s.size())) ::shutdown(fd, SHUT_RDWR);
}

std::string numbers(char what, std::initializer_list<i32> v) {
    std::string s(1, what);
    for (i32 n : v) s += " " + std::to_string(n);
    return s;
}

// ---- composing ----------------------------------------------------------------------------

u32 mix(u32 s, u32 d, u32 a) {
    u32 rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * (255 - a)) / 255 & 0xFF00FF;
    u32 g = ((s & 0xFF00) * a + (d & 0xFF00) * (255 - a)) / 255 & 0xFF00;
    return rb | g;
}

void copy_window(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    Rect r = intersect(r0, Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
    u32* out = frame_pixels();
    for (i32 y = r.top; y < r.bottom; ++y)
        std::memcpy(out + size_t(y) * g_w + r.left, w->surf + size_t(y - wr.top) * w->surf_w + (r.left - wr.left),
                    size_t(r.width()) * 4);
}

// Where a window's frame extends into its client area it is behind what the program drew, whose
// colours are multiplied by alpha.
void show_glass(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    for (const Rect& s : glass_region(w)) {
        Rect r = intersect(intersect(r0, s), Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
        if (r.empty()) continue;
        Painter p(frame_pixels(), g_w, g_h, r);
        draw_glass(p, w);
        r = intersect(r, w->client());
        for (i32 y = r.top; y < r.bottom; ++y) {
            const u32* from = w->surf + size_t(y - wr.top) * w->surf_w - wr.left;
            u32* to = frame_pixels() + size_t(y) * g_w;
            for (i32 x = r.left; x < r.right; ++x) {
                u32 f = from[x], back = mix(0, to[x], f >> 24), out = 0;
                for (int sh : {16, 8, 0}) out |= std::min<u32>(255, (f >> sh & 0xFF) + (back >> sh & 0xFF)) << sh;
                to[x] = out;
            }
        }
    }
}

// A window without a bitmap of its own (WS_EX_NOREDIRECTIONBITMAP) shows what is behind it where its
// children have drawn nothing: the desktop's icons are such a layer.
bool see_through(Window* w) { return (w->exstyle() & 0x200000) && !w->overlays; }

void blend_window(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    Rect r = intersect(r0, Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
    u32* out = frame_pixels();
    for (i32 y = r.top; y < r.bottom; ++y) {
        const u32* from = w->surf + size_t(y - wr.top) * w->surf_w - wr.left;
        u32* to = out + size_t(y) * g_w;
        for (i32 x = r.left; x < r.right; ++x) {
            u32 s = from[x];
            if ((w->layered & 1) && (s & 0xFFFFFF) == w->colorkey) continue;
            if ((w->layered & 4) || see_through(w)) {  // premultiplied, with a constant on top
                u32 a = (s >> 24) * w->alpha / 255, d = to[x];
                auto ch = [&](int sh) { return std::min<u32>(255, (s >> sh & 0xFF) * w->alpha / 255 + (d >> sh & 0xFF) * (255 - a) / 255) << sh; };
                to[x] = ch(16) | ch(8) | ch(0);
            } else {
                to[x] = w->alpha == 255 ? s : mix(s, to[x], w->alpha);
            }
        }
    }
}

// What DirectComposition shows on top of a window and the windows in it.
void lay_over(Window* w, const Rect& r0) {
    Rect r = intersect(r0, w->client());
    if (r.empty() || !w->visible()) return;
    const Rect at = w->client();
    if (w->over)
        for (i32 y = r.top; y < std::min(r.bottom, at.top + w->over_h); ++y) {
            const u32* from = w->over + size_t(y - at.top) * w->over_w - at.left;
            u32* to = frame_pixels() + size_t(y) * g_w;
            for (i32 x = r.left; x < std::min(r.right, at.left + w->over_w); ++x) {
                u32 s = from[x], a = s >> 24;
                if (a == 255) to[x] = s;
                else if (s) {
                    u32 d = to[x], k = 256 - a - (a >> 7);
                    to[x] = s + (((d & 0xFF00FF) * k >> 8 & 0xFF00FF) | ((d >> 8 & 0xFF00FF) * k & 0xFF00FF00));
                }
            }
        }
    std::vector<Window*> kids;
    for (Window* k = w->first_child(); k; k = k->next()) kids.push_back(k);
    for (size_t i = kids.size(); i-- > 0;) lay_over(kids[i], r);
}

void compose(const Rect& dirty) {
    Rects left{dirty};
    struct Later { Window* w; Rects r; };
    std::vector<Later> later;
    if (ready()) {
        for (Window* w = desktop()->first_child(); w && !left.empty(); w = w->next()) {
            if (!w->visible() || !w->surf || w->destroying) continue;
            if (w->layered && !(w->layered & 8)) continue;  // not told how to look yet
            Rects mine = intersect_with(left, w->rect());
            if (mine.empty()) continue;
            if (w->has_shape) mine = intersect_all(mine, shifted(Rects(w->shape.begin(), w->shape.end()), w->rect().left, w->rect().top));
            if ((w->layered & ~0x88 && !((w->layered & 7) == 2 && w->alpha == 255)) || see_through(w)) {
                later.push_back({w, mine});
                continue;
            }
            for (const Rect& r : mine) {
                copy_window(w, r);
                if (w->glass) show_glass(w, r);
                if (w->overlays) lay_over(w, r);
                subtract(left, r);
            }
        }
    }
    const u32* bg = reinterpret_cast<const u32*>(display().background);
    for (const Rect& r : left)
        for (i32 y = r.top; y < r.bottom; ++y) {
            u32* to = frame_pixels() + size_t(y) * g_w;
            if (bg) std::memcpy(to + r.left, bg + size_t(y) * g_w + r.left, size_t(r.width()) * 4);
            else std::fill(to + r.left, to + r.right, 0x00A56E3A);
        }
    for (size_t i = later.size(); i-- > 0;)
        for (const Rect& r : later[i].r) {
            blend_window(later[i].w, r);
            if (later[i].w->overlays) lay_over(later[i].w, r);
        }
    if (ready()) draw_caret(frame_pixels(), g_w, g_h, dirty);
}

void write_bmp(const std::string& path) {
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    u8 h[54] = {'B', 'M'};
    auto p32 = [&](int at, u32 v) { std::memcpy(h + at, &v, 4); };
    u32 bytes = static_cast<u32>(g_w * g_h * 4);
    p32(2, 54 + bytes);
    p32(10, 54);
    p32(14, 40);
    p32(18, static_cast<u32>(g_w));
    p32(22, static_cast<u32>(-g_h));
    p32(26, 1 | 32 << 16);
    p32(34, bytes);
    bool ok = ::write(fd, h, 54) == 54;
    const u8* p = g_frame + kFrameHeader;
    for (u32 left = bytes; ok && left;) {
        ssize_t n = ::write(fd, p, left);
        if (n <= 0) ok = false;
        else {
            p += n;
            left -= static_cast<u32>(n);
        }
    }
    ::close(fd);
    if (ok) ::rename(tmp.c_str(), path.c_str());
}

std::string escape(const std::u16string& s) {
    std::string out;
    for (char ch : cp_from_utf16(65001, s)) {
        if (ch == '\r') continue;
        if (ch == '\n') out += "\\n";
        else if (ch == '\\') out += "\\\\";
        else out += ch;
    }
    return out;
}

bool g_records = false;  // a program has recorded

// Tells the display what else changed: the caret, the clipboard, the number of windows.
struct Outside {
    Rect caret;
    u32 clip = 0;
    i32 windows = -1;
    bool records = false;
    int client = -1;
    std::vector<std::string> look() {
        std::vector<std::string> out;
        if (int now = g_client.load(); now != client) {
            *this = Outside{};
            client = now;
        }
        if (client < 0 || !ready()) return out;
        Rect k;
        if (!caret_position(k)) k = Rect{};
        if (std::memcmp(&k, &caret, sizeof k) != 0) {
            caret = k;
            out.push_back(numbers('i', {k.left, k.top, k.width(), k.height()}));
        }
        if (session_has(SLOT_CLIPBOARD) && clipboard_sequence() != clip) {
            clip = clipboard_sequence();
            std::u16string s;
            if (clipboard_text(s) && s.size() < 100000) out.push_back("p " + escape(s));
        }
        i32 n = 0;
        for (Window* w = desktop()->first_child(); w; w = w->next())
            if (w->visible() && !w->server_proc && w->rect().width() > 1) ++n;
        if (n != windows) {
            windows = n;
            out.push_back(numbers('n', {n}));
        }
        if (g_records && !records) {
            records = true;
            out.push_back(numbers('a', {1}));
        }
        return out;
    }
};

pid_t run_program(const std::string& line, bool service = false);

// The program that has Android's audio (driver/sound), next to the kernel under its own name or the
// one files need to be unpacked from an app. It runs while something plays or records.
struct SoundProcess {
    sound::Shared* shared = nullptr;
    pid_t pid = -1;
    u64 started = 0;

    void look(u64 now) {
        if (!shared) {
            void* p = mmap(nullptr, sound::kHeader, PROT_READ | PROT_WRITE, MAP_SHARED, kSoundFd, 0);
            if (p == MAP_FAILED) return;
            shared = static_cast<sound::Shared*>(p);
        }
        if (pid > 0 && kill(pid, 0) != 0) {
            pid = -1;
            shared->alive = 0;
            shared->wanted = std::any_of(std::begin(shared->streams), std::end(shared->streams), [](auto& s) { return s.pid && s.running; });
        }
        if (!g_records)
            g_records = std::any_of(std::begin(shared->streams), std::end(shared->streams), [](auto& s) { return s.pid && s.running && s.recording; });
        if (pid > 0 || !shared->wanted || now - started < 500) return;
        started = now;
        char self[512];
        ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
        if (n <= 0) return;
        std::string dir(self, n);
        dir.resize(dir.rfind('/') + 1);
        std::string path;
        for (const char* name : {"pntsound", "libpntsound.so"})
            if (path.empty() && access((dir + name).c_str(), X_OK) == 0) path = dir + name;
        if (path.empty()) return;
        pid = fork();
        if (pid) return;
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        for (int s : {SIGCHLD, SIGPIPE}) signal(s, SIG_DFL);
        int fd = fcntl(kSoundFd, F_DUPFD, 200);
        dup2(fd, 3);
        syscall(SYS_close_range, 4, ~0u, 0);
        execl(path.c_str(), "pntsound", nullptr);
        _exit(127);
    }
};

bool signalled(const char16_t* event) {
    std::lock_guard lk(wait_mutex());
    ke::Guard g;
    ke::Cell* cell = ke::find_name(event);
    return cell && cell->state;
}

[[noreturn]] void compose_loop(bool write_file) {
    const char* path = write_file ? std::getenv("POCKETNT_SCREEN") : nullptr;
    auto* h = reinterpret_cast<FrameHeader*>(g_frame);
    u64 written = 0, last_reap = 0;
    pid_t loader = -1, lsass = -1, logon = -1;
    bool unwritten = false;
    Outside outside;
    SoundProcess sounds;
    ShmEvent* ev;
    {
        UserGuard g;
        ev = &display().ev;
    }
    for (;;) {
        u32 seen = ev->seq.load();
        Rect dirty;
        std::vector<std::string> lines;
        {
            UserGuard g;
            std::swap(dirty, display().dirty);
            dirty = intersect(dirty, Rect{0, 0, g_w, g_h});
            if (!dirty.empty()) compose(dirty);
            lines = outside.look();
        }
        if (!dirty.empty()) {
            h->frames.fetch_add(1, std::memory_order_release);
            say(numbers('d', {dirty.left, dirty.top, dirty.width(), dirty.height()}));
            unwritten = true;
        }
        for (auto& l : lines) say(l);
        if (display().said) {
            say(std::string("s ") + display().message);
            display().said = 0;
        }
        if (u32 how = display().ending) {
            say(numbers('x', {how == 2}));
            if (path) write_bmp(path);
            ke::kill_all();
            _exit(0);
        }
        u64 t = now_ms();
        if (path && unwritten && t - written >= 200) {
            write_bmp(path);
            written = now_ms();
            unwritten = false;
        }
        if (t - last_reap >= 500) {
            last_reap = t;
            ke::reap_dead();
            if (ready()) {
                UserGuard g;
                for (u32 pid : gui_processes())
                    if (!process_alive(pid)) {
                        logf("[session] process %u died", pid);
                        process_gone(pid);
                    }
            }
        }
        if (display().services == 1) {
            display().services = 2;
            lsass = run_program("r\t--no-console\t--system\tlsass.exe", true);
        } else if (display().services == 2) {
            if (kill(lsass, 0) != 0) {  // it has made its databases (nt/accounts.cpp), or cannot run
                ke::reap_dead();
                if (display().accounts.exchange(0) != kAccountsMaking) display().accounts = kAccountsReady;
                else lsass = run_program("r\t--no-console\t--system\tlsass.exe", true);
                if (display().accounts == kAccountsReady) display().services = 3;
            } else if (display().accounts != kAccountsMaking && signalled(u"\\SAM_SERVICE_STARTED")) {
                display().services = 3;
                logon = run_program("r\t--no-console\t--system\tpntshell.exe\tlogon", true);
                run_program("r\t--no-console\t--system\tservices.exe", true);
            }
        }
        sounds.look(t);
        // Its process ends at once if the services it calls are not there yet.
        if (display().event_log == 1 && display().services == 3 && signalled(u"\\BaseNamedObjects\\SC_AutoStartComplete")) {
            display().event_log = 2;
            run_program("r\t--no-console\t--system\tsc.exe\tstart\tEventLog", true);
        }
        if (logon > 0 && kill(logon, 0) != 0) {
            logon = -1;
            display().accounts = kAccountsReady;
        }
        if (display().theme == 1) {
            display().theme = 2;
            setenv("POCKETNT_THEME_LOADER", "1", 1);
            loader = run_program("r\t--no-console\trundll32.exe\tUXInit.dll,ThemesOnEarlyCreateSession", true);
            unsetenv("POCKETNT_THEME_LOADER");
        } else if (display().theme == 2 && (loader < 0 || kill(loader, 0) != 0)) {
            display().theme = 3;
        }
        // At most about 120 frames a second.
        if (!dirty.empty()) ::usleep(6000);
        ev->wait(seen, display().theme == 2 || display().services == 2 || logon > 0 ? 10 : unwritten && path ? 50 : 250);
    }
}

// ---- input --------------------------------------------------------------------------------

// service: one that does not keep the session alive.
pid_t run_program(const std::string& line, bool service) {
    std::vector<std::string> args = {"pocketnt"};
    args.insert(args.end(), g_args.begin(), g_args.end());
    for (size_t at = line.find('\t'); at != std::string::npos;) {
        size_t next = line.find('\t', at + 1);
        args.push_back(line.substr(at + 1, next == std::string::npos ? next : next - at - 1));
        at = next;
    }
    if (args.size() == g_args.size() + 1) return -1;
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid) return pid;
    for (int s : {SIGCHLD, SIGPIPE}) signal(s, SIG_DFL);
    int null = ::open("/dev/null", O_RDONLY);
    dup2(null, 0);
    if (service) {
        ::close(kLivenessFd);
        prctl(PR_SET_PDEATHSIG, SIGKILL);  // the host normally ends the services; this is for when it cannot
    }
    execv("/proc/self/exe", argv.data());
    _exit(127);
}

void take_line(const std::string& line) {
    if (line.empty()) return;
    if (line[0] == 'r') {
        run_program(line);
        return;
    }
    if (!ready()) {
        if (line[0] == 'p') {
            std::lock_guard lk(g_held_mu);
            g_held_clip = line;
        }
        return;
    }
    std::string held;
    {
        std::lock_guard lk(g_held_mu);
        std::swap(held, g_held_clip);
    }
    if (!held.empty() && line[0] != 'p') input_line(held);
    input_line(line);
}

void follow_input_file(std::string p) {
    off_t pos = 0;  // for a plain file: what has been read; it is followed as it grows
    for (;;) {
        int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            ::usleep(200000);
            continue;
        }
        struct stat st {};
        bool plain = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
        if (plain) ::lseek(fd, pos, SEEK_SET);
        std::string line;
        char buf[512];
        ssize_t n;
        while ((n = ::read(fd, buf, sizeof buf)) > 0)
            for (ssize_t i = 0; i < n; ++i) {
                if (plain) ++pos;
                if (buf[i] == '\n') {
                    take_line(line);
                    line.clear();
                } else {
                    line.push_back(buf[i]);
                }
            }
        ::close(fd);
        if (!line.empty()) {
            if (plain) pos -= static_cast<off_t>(line.size());  // its end is still to come
            else take_line(line);
        }
        ::usleep(30000);
    }
}

bool send_frame(int fd) {
    std::string s = numbers('f', {g_w, g_h, g_w * 4, static_cast<i32>(kFrameHeader)}) + "\n";
    iovec io{s.data(), s.size()};
    char ctl[CMSG_SPACE(sizeof(int))] = {};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = ctl;
    m.msg_controllen = sizeof ctl;
    cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    int f = kFrameFd;
    std::memcpy(CMSG_DATA(c), &f, sizeof f);
    return ::sendmsg(fd, &m, MSG_NOSIGNAL) == static_cast<ssize_t>(s.size());
}

void serve(int listener) {
    for (;;) {
        int fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) {
            ::usleep(100000);
            continue;
        }
        ucred who{};
        socklen_t n = sizeof who;
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &n) != 0 || who.uid != getuid() || !send_frame(fd)) {
            ::close(fd);
            continue;
        }
        {
            std::lock_guard lk(g_send_mu);
            g_client = fd;
        }
        {
            UserGuard g;
            display().dirty = Rect{0, 0, g_w, g_h};
            display().ev.notify_all();
        }
        std::string line;
        char buf[4096];
        ssize_t k;
        while ((k = ::recv(fd, buf, sizeof buf, 0)) > 0)
            for (ssize_t i = 0; i < k; ++i) {
                if (buf[i] == '\n') {
                    take_line(line);
                    line.clear();
                } else {
                    line.push_back(buf[i]);
                }
            }
        std::lock_guard lk(g_send_mu);
        g_client = -1;
        ::close(fd);
    }
}

}  // namespace

bool want_services() {
    if (fcntl(kLivenessFd, F_GETFD) < 0) return false;
    u32 none = 0;
    if (display().services.compare_exchange_strong(none, 1)) display().ev.notify_all();
    return true;
}

void want_event_log() {
    u32 none = 0;
    if (display().event_log.compare_exchange_strong(none, 1)) display().ev.notify_all();
}

bool tell_display(const std::string& text) {
    if (text.size() >= sizeof display().message) return false;
    for (int tries = 0; display().said; ++tries) {
        if (tries > 200) return false;
        ::usleep(5000);
    }
    UserGuard g;
    if (display().said) return false;
    std::memcpy(display().message, text.c_str(), text.size() + 1);
    display().said = 1;
    display().ev.notify_all();
    return true;
}

void end_session(bool restart) {
    display().ending = restart ? 2 : 1;
    display().ev.notify_all();
}

bool theme_loader() { return std::getenv("POCKETNT_THEME_LOADER") != nullptr; }

void want_theme() {
    if (fcntl(kLivenessFd, F_GETFD) < 0) return;  // the loader itself, or a service
    for (auto* f : {u"\\SystemRoot\\System32\\UXInit.dll", u"\\SystemRoot\\System32\\rundll32.exe",
                    u"\\SystemRoot\\Resources\\Themes\\aero\\aero.msstyles"}) {
        ResolvedPath rp;
        if (!nt_success(resolve_nt_path(f, rp)) || !rp.exists) return;
    }
    u32 none = 0;
    if (display().theme.compare_exchange_strong(none, 1)) display().ev.notify_all();
    u64 until = now_ms() + 15000;
    while (display().theme != 3 && now_ms() < until) ::usleep(4000);
}

void host_main(int liveness, int liveness_write, int w, int h, const std::string& socket,
               const std::vector<std::string>& kernel_args) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);  // started programs are reaped automatically
    signal(SIGINT, SIG_IGN);
    trap_report_init();
    g_w = w;
    g_h = h;
    g_args = kernel_args;
    g_frame = static_cast<u8*>(mmap(nullptr, kFrameHeader + size_t(w) * h * 4, PROT_READ | PROT_WRITE, MAP_SHARED, kFrameFd, 0));
    if (g_frame == MAP_FAILED) fatal("cannot map the frame: %s", strerror(errno));
    auto* fh = reinterpret_cast<FrameHeader*>(g_frame);
    fh->magic = 0x46544E50;  // 'PNTF'
    fh->width = static_cast<u32>(w);
    fh->height = static_cast<u32>(h);
    fh->stride = static_cast<u32>(w * 4);
    if (!socket.empty()) {
        // Programs inherit the write end of the liveness pipe; this host stays for the display.
        if (liveness_write != kLivenessFd) {
            dup2(liveness_write, kLivenessFd);
            ::close(liveness_write);
        }
        fcntl(liveness, F_SETFD, FD_CLOEXEC);
        int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::strncpy(a.sun_path + 1, socket.c_str(), sizeof a.sun_path - 2);
        socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + std::min(socket.size(), sizeof a.sun_path - 2));
        if (s < 0 || ::bind(s, reinterpret_cast<sockaddr*>(&a), len) != 0 || ::listen(s, 4) != 0)
            fatal("session socket %s: %s", socket.c_str(), strerror(errno));
        std::thread(serve, s).detach();
        compose_loop(false);
    }
    if (const char* in = std::getenv("POCKETNT_INPUT")) std::thread(follow_input_file, std::string(in)).detach();
    std::thread([liveness, launcher = getppid()] {
        char b;
        while (::read(liveness, &b, 1) < 0 && errno == EINTR) {}
        // The first program and all it started are gone. What the services started for the user
        // stays as long as it shows a window, and has a while to come up with one.
        for (u64 until = now_ms() + 10000; now_ms() < until; ::usleep(100000)) {
            std::vector<u32> left = ke::user_programs();
            if (left.empty() || getppid() != launcher) break;
            UserGuard g;
            for (Window* w = desktop()->first_child(); w; w = w->next())
                if (w->visible() && std::find(left.begin(), left.end(), w->pid) != left.end()) until = now_ms() + 10000;
        }
        ke::kill_all();  // the services
        _exit(0);
    }).detach();
    compose_loop(true);
}

}  // namespace pn::win32k
