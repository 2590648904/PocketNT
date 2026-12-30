#pragma once
// What an ordinary Linux does in another way than Android. The kernel is one and the same program on both; it asks
// here where it is. On Android nothing of this is used.
#include <ctime>
#include <string>
#include <vector>

#include "nt.hpp"

namespace pn {

bool on_linux();  // not on Android

// Whether programs can run here. Ends with a message that says what is missing if not. For the first process only.
void linux_check(const std::string& root);
// Lets the other processes of the session read and write this one's memory, where Linux keeps that to parents (Yama).
void linux_allow_peers();

// The time zone: its name ("Europe/Berlin"; empty if there is none), and what it adds to UTC, in seconds.
std::string linux_zone();
i32 linux_seconds_east(time_t t);

// Has the computer's name servers answer a DNS packet. There is always a reply, if only that none of them could be reached.
std::string linux_ask_dns(const std::string& packet);

// The file with all certificate authorities the computer trusts, as PEM.
std::string linux_authorities();

}  // namespace pn
