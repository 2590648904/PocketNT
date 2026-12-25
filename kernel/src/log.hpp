#pragma once
#include <cstdarg>

namespace pn {

// 0 = errors only, 1 = info, 2 = every system call, 3 = arguments too.
extern int g_verbose;

void log_open(const char* path);
int log_fd();
// Starts every line with this (a child process names itself).
void log_set_prefix(const char* prefix);
[[gnu::format(printf, 1, 2)]] void logf(const char* fmt, ...);
[[noreturn, gnu::format(printf, 1, 2)]] void fatal(const char* fmt, ...);

#define PN_INFO(...) do { if (::pn::g_verbose >= 1) ::pn::logf(__VA_ARGS__); } while (0)
#define PN_TRACE(...) do { if (::pn::g_verbose >= 2) ::pn::logf(__VA_ARGS__); } while (0)

}  // namespace pn
