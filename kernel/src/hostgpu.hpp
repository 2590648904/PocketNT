// What the phone's Vulkan driver says about its GPU, for Windows programs and the registry.
#pragma once
#include <string>
#include <vector>

#include "nt.hpp"

namespace pn {

struct HostGpuHeap {
    u64 size = 0, budget = 0, usage = 0;
    u32 flags = 0;
};

struct HostGpuInfo {
    bool valid = false;
    std::string name, driver_name, driver_info;
    u32 vendor_id = 0, device_id = 0, device_type = 0;
    u32 api_version = 0, driver_version = 0, driver_id = 0;
    u32 feature_flags = 0;
    u32 max_image_dimension_2d = 0, max_compute_invocations = 0, max_vertex_bindings = 0;
    u8 device_uuid[16] = {}, driver_uuid[16] = {};
    std::vector<HostGpuHeap> heaps;
    bool has_memory_budget = false;
};

// Asks pntgpu --info once per process. Invalid when Vulkan or pntgpu is not there.
const HostGpuInfo& host_gpu_info();

struct HostGpuMemory {
    bool valid = false;
    u64 dedicated = 0, shared = 0;
    u64 dedicated_budget = 0, shared_budget = 0;
};
// How the Vulkan heaps divide memory: heaps the processor cannot see are dedicated VRAM;
// the rest is shared with the system. Zero when Vulkan could not tell.
HostGpuMemory host_gpu_memory();

// The GPU's name as a Windows string, empty if it could not be found.
std::u16string host_gpu_name();

// Best effort from the phone's sysfs, in percent; -1 when Android does not let an app read it.
int host_gpu_utilization();

}  // namespace pn
