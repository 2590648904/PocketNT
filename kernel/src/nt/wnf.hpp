// States of the Windows Notification Facility that the kernel itself publishes.
#pragma once
#include "../nt.hpp"

namespace pn {

// The name of a state of ours; number: 21 bits. Its upper half is 0, as 32-bit programs get only the lower one from NtPowerInformation.
u64 wnf_name(u32 number);
void wnf_publish(u64 name, const void* data, u32 size);  // does nothing if the state holds that already

}  // namespace pn
