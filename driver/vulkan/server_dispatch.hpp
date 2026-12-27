// Bounds-checked command dispatcher for the Vulkan daemon ring. Separates wire validation
// from Vulkan backend calls so malformed guest commands fail cleanly without crashing the host.
#pragma once

#include <cstdint>

#include "../common/vk_protocol.hpp"
#include "ring.hpp"

namespace pntvk {

enum class DispatchStatus : int {
    Ok = 0,
    Empty = 1,
    Malformed = -1,
    HandlerError = -2,
};

struct Backend {
    virtual ~Backend() = default;
    virtual bool on_command(const Command& hdr, const u8* payload, u32 size) = 0;
};

// Drains up to `max_commands` from `ring`, validating every header and passing commands to `backend`.
DispatchStatus drain_ring(const RingView& ring, Backend& backend, u32 max_commands, u32* handled_out = nullptr);

}  // namespace pntvk
