#pragma once
#include "../../../driver/common/protocol.hpp"
#include "../nt.hpp"

namespace pn::win32k {

// What the driver for the phone's GPU (driver/umd) asks of the kernel.
NTSTATUS gpu_escape(::gpu::Escape& e);

}  // namespace pn::win32k
