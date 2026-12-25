#include "fs.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#include <mutex>
#include <unordered_map>
#include <vector>

namespace pn {

static std::string g_root;

void fs_init(const std::string& root) {
    g_root = root;
    while (g_root.size() > 1 && g_root.back() == '/') g_root.pop_back();
}

const std::string& fs_root() { return g_root; }

static bool ieq(const std::u16string& a, const std::u16string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char16_t x = a[i], y = b[i];
        if (x >= u'a' && x <= u'z') x -= 32;
        if (y >= u'a' && y <= u'z') y -= 32;
        if (x != y) return false;
    }
    return true;
}

static bool starts_with_i(const std::u16string& s, const std::u16string& prefix) {
    return s.size() >= prefix.size() && ieq(s.substr(0, prefix.size()), prefix);
}

static std::u16string fold(std::u16string s) {
    for (char16_t& c : s)
        if (c >= u'a' && c <= u'z') c -= 32;
    return s;
}

// The names in a directory, for as long as its modification time stands. Most lookups are for
// files that are not there, and System32 has thousands that are.
struct Listing {
    timespec changed{};
    bool settled = false;  // read long enough after the last change to have it all
    std::unordered_map<std::u16string, std::string> names;
};
static std::mutex g_listings_mu;
static std::unordered_map<std::string, Listing> g_listings;

// Finds the entry of dir whose name matches comp case-insensitively.
static bool find_entry(const std::string& dir, const std::string& comp, std::string& out) {
    struct stat sb;
    std::string exact = dir + "/" + comp;
    if (lstat(exact.c_str(), &sb) == 0) {
        out = comp;
        return true;
    }
    if (stat(dir.empty() ? "/" : dir.c_str(), &sb) != 0) return false;
    std::u16string want = fold(widen(comp));
    std::lock_guard lk(g_listings_mu);
    if (g_listings.size() > 512) g_listings.clear();
    Listing& l = g_listings[dir];
    if (!l.settled || l.changed.tv_sec != sb.st_mtim.tv_sec || l.changed.tv_nsec != sb.st_mtim.tv_nsec) {
        timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        l.changed = sb.st_mtim;
        l.settled = (now.tv_sec - sb.st_mtim.tv_sec) * 1000000000ll + now.tv_nsec - sb.st_mtim.tv_nsec > 50000000;
        l.names.clear();
        DIR* d = opendir(dir.empty() ? "/" : dir.c_str());
        if (!d) return false;
        while (dirent* e = readdir(d)) l.names.emplace(fold(widen(e->d_name)), e->d_name);
        closedir(d);
    }
    auto it = l.names.find(want);
    if (it == l.names.end()) return false;
    out = it->second;
    return true;
}

static bool device_name(const std::u16string& name, std::u16string& dev) {
    static const char16_t* devs[] = {u"NUL", u"CON", u"CONIN$", u"CONOUT$", u"CONERR$", u"Nsi", u"MountPointManager", u"PntSound"};
    for (auto* d : devs) {
        if (ieq(name, d)) {
            dev = d;
            return true;
        }
    }
    return false;
}

NTSTATUS resolve_nt_path(const std::u16string& nt_in, ResolvedPath& out) {
    out = {};
    std::u16string p = nt_in;
    for (auto& c : p)
        if (c == u'/') c = u'\\';

    std::u16string drive_rel;  // path after "X:"
    char16_t drive = 0;
    auto take_drive = [&](size_t prefix) -> bool {
        if (p.size() < prefix + 2 || p[prefix + 1] != u':') return false;
        drive = p[prefix];
        if (drive >= u'a' && drive <= u'z') drive -= 32;
        drive_rel = p.substr(prefix + 2);
        return true;
    };

    if (starts_with_i(p, u"\\??\\") || starts_with_i(p, u"\\DosDevices\\") || starts_with_i(p, u"\\GLOBAL??\\")) {
        size_t pre = p.find(u'\\', 1) + 1;
        std::u16string rest = p.substr(pre);
        std::u16string dev;
        if (device_name(rest, dev)) {
            out.device = dev;
            return st::SUCCESS;
        }
        if (starts_with_i(rest, u"PIPE\\")) {  // \\.\pipe\name
            out.device = u"NamedPipe\\" + rest.substr(5);
            return st::SUCCESS;
        }
        // The names the mount manager gives volumes (nt/mount.cpp).
        if (starts_with_i(rest, u"Volume{504e5400-0000-0000-0000-00000000000") && rest.size() >= 44 && rest[43] == u'}')
            p = p.substr(0, pre) + (rest[42] == u'9' ? u"Z:" : u"C:") + rest.substr(44);
        if (!take_drive(pre)) {
            if (starts_with_i(rest, u"UNC\\")) return st::OBJECT_PATH_NOT_FOUND;
            return st::OBJECT_NAME_NOT_FOUND;
        }
    } else if (starts_with_i(p, u"\\SystemRoot")) {
        drive = u'C';
        drive_rel = u"\\Windows" + p.substr(11);
    } else if (starts_with_i(p, u"\\Device\\HarddiskVolume")) {
        size_t s = p.find(u'\\', 8);
        s = p.find(u'\\', s + 1);
        drive = u'C';
        drive_rel = s == std::u16string::npos ? u"\\" : p.substr(s);
    } else if (starts_with_i(p, u"\\Device\\")) {
        out.device = p.substr(8);
        return st::SUCCESS;
    } else if (p.size() >= 2 && p[1] == u':') {
        take_drive(0);
    } else {
        return st::OBJECT_PATH_SYNTAX_BAD;
    }

    std::string host;
    if (drive == u'C')
        host = g_root;
    else if (drive == u'Z')
        host = "";
    else
        return st::OBJECT_PATH_NOT_FOUND;

    // Split into components.
    std::vector<std::u16string> comps;
    size_t i = 0;
    while (i < drive_rel.size()) {
        while (i < drive_rel.size() && drive_rel[i] == u'\\') ++i;
        size_t j = drive_rel.find(u'\\', i);
        if (j == std::u16string::npos) j = drive_rel.size();
        if (j > i) {
            std::u16string c = drive_rel.substr(i, j - i);
            if (c == u"..") {
                if (!comps.empty()) comps.pop_back();
            } else if (c != u".") {
                comps.push_back(c);
            }
        }
        i = j;
    }

    std::string cur = host.empty() ? "" : host;
    out.parent_exists = true;
    for (size_t k = 0; k < comps.size(); ++k) {
        std::string name = narrow(comps[k]);
        std::string real;
        std::string dir = cur.empty() ? "/" : cur;
        bool last = k + 1 == comps.size();
        if (find_entry(dir == "/" ? "" : cur, name, real)) {
            cur = cur + "/" + real;
        } else {
            if (!last) {
                out.parent_exists = false;
                out.host = cur + "/" + name;
                return st::OBJECT_PATH_NOT_FOUND;
            }
            cur = cur + "/" + name;
            out.host = cur;
            out.exists = false;
            return st::SUCCESS;
        }
    }
    if (cur.empty()) cur = "/";
    struct stat sb;
    // Windows' own library for audio devices needs its audio service, and that a sound card's driver:
    // who loads it gets ours (driver/audio).
    if (drive == u'C' && comps.size() == 3 && ieq(comps[2], u"MMDevAPI.dll") && ieq(comps[1], u"System32")) {
        std::string ours = cur.substr(0, cur.rfind('/') + 1) + "pntaudio.dll";
        if (stat(ours.c_str(), &sb) == 0) cur = ours;
    }
    out.host = cur;
    out.exists = stat(cur.c_str(), &sb) == 0;
    return st::SUCCESS;
}

std::u16string host_to_dos(const std::string& host) {
    std::string rel;
    char16_t drive;
    if (!g_root.empty() && host.compare(0, g_root.size(), g_root) == 0 &&
        (host.size() == g_root.size() || host[g_root.size()] == '/')) {
        drive = u'C';
        rel = host.substr(g_root.size());
    } else {
        drive = u'Z';
        rel = host;
    }
    std::u16string out;
    out += drive;
    out += u':';
    std::u16string w = widen(rel);
    for (auto& c : w)
        if (c == u'/') c = u'\\';
    out += w.empty() ? u"\\" : w;
    return out;
}

}  // namespace pn
