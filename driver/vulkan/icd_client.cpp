#include "icd_client.hpp"

#include <cstring>
#include <utility>

namespace pntvk {

IcdClient::IcdClient(EscapeFn escape) : escape_(std::move(escape)) {}

bool IcdClient::connect() {
    if (!escape_) return false;
    Escape e{};
    e.magic = Escape::kMagic;
    e.op = Escape::Connect;
    if (escape_(e) != 0 || !e.p) return false;
    header_ = reinterpret_cast<Header*>(static_cast<uintptr_t>(e.p));
    ring_.data = reinterpret_cast<u8*>(header_) + kHeaderBytes;
    ring_.capacity = kRingSize;
    ring_.head = &header_->head;
    ring_.tail = &header_->tail;
    return true;
}

void IcdClient::disconnect() {
    if (escape_) {
        Escape e{};
        e.magic = Escape::kMagic;
        e.op = Escape::Disconnect;
        (void)escape_(e);
    }
    header_ = nullptr;
    ring_ = {};
}

bool IcdClient::query(Op op, const void* in, u32 in_size, void* out, u32 out_size, u32* bytes_written) {
    if (!connected() || !escape_) return false;
    if (in_size > kMaxQueryBytes || out_size > kMaxQueryBytes) return false;
    QueryBuffer qb{};
    qb.in_ptr = in ? static_cast<u64>(reinterpret_cast<uintptr_t>(in)) : 0;
    qb.out_ptr = out ? static_cast<u64>(reinterpret_cast<uintptr_t>(out)) : 0;
    qb.in_size = in_size;
    qb.out_size = out_size;
    qb.bytes_written = 0;
    qb.op = static_cast<u32>(op);

    Escape e{};
    e.magic = Escape::kMagic;
    e.op = Escape::Query;
    e.p = static_cast<u64>(reinterpret_cast<uintptr_t>(&qb));
    if (escape_(e) != 0) return false;
    if (bytes_written) *bytes_written = qb.bytes_written;
    return true;
}

bool IcdClient::get_instance_version(u32& out_version) {
    u32 written = 0;
    return query(Op::GetInstanceVersion, nullptr, 0, &out_version, sizeof(out_version), &written) && written == sizeof(out_version);
}

bool IcdClient::enumerate_instance_extensions(std::vector<ExtensionPropertyPayload>& out_exts) {
    out_exts.clear();
    const u32 max_items = kMaxQueryBytes / sizeof(ExtensionPropertyPayload);
    std::vector<ExtensionPropertyPayload> buf(max_items);
    u32 written = 0;
    if (!query(Op::EnumerateInstanceExtensions, nullptr, 0, buf.data(), static_cast<u32>(buf.size() * sizeof(ExtensionPropertyPayload)), &written))
        return false;
    const size_t count = written / sizeof(ExtensionPropertyPayload);
    buf.resize(count);
    out_exts = std::move(buf);
    return true;
}

bool IcdClient::enumerate_physical_devices(std::vector<u64>& out_handles) {
    out_handles.clear();
    std::vector<u64> buf(16);
    u32 written = 0;
    if (!query(Op::EnumeratePhysicalDevices, nullptr, 0, buf.data(), static_cast<u32>(buf.size() * sizeof(u64)), &written))
        return false;
    buf.resize(written / sizeof(u64));
    out_handles = std::move(buf);
    return true;
}

bool IcdClient::get_physical_device_properties(u64 device, PhysicalDevicePropsPayload& out_props) {
    u32 written = 0;
    return query(Op::GetPhysicalDeviceProperties, &device, sizeof(device), &out_props, sizeof(out_props), &written) && written == sizeof(out_props);
}

bool IcdClient::get_physical_device_queue_families(u64 device, std::vector<QueueFamilyPropsPayload>& out_queues) {
    out_queues.clear();
    std::vector<QueueFamilyPropsPayload> buf(32);
    u32 written = 0;
    if (!query(Op::GetPhysicalDeviceQueueFamilies, &device, sizeof(device), buf.data(), static_cast<u32>(buf.size() * sizeof(QueueFamilyPropsPayload)), &written))
        return false;
    buf.resize(written / sizeof(QueueFamilyPropsPayload));
    out_queues = std::move(buf);
    return true;
}

bool IcdClient::get_physical_device_memory_properties(u64 device, MemoryPropertiesPayload& out_memory) {
    u32 written = 0;
    return query(Op::GetPhysicalDeviceMemoryProperties, &device, sizeof(device), &out_memory, sizeof(out_memory), &written) && written == sizeof(out_memory);
}

bool IcdClient::get_physical_device_features(u64 device, PhysicalDeviceFeaturesPayload& out_features) {
    u32 written = 0;
    return query(Op::GetPhysicalDeviceFeatures, &device, sizeof(device), &out_features, sizeof(out_features), &written) && written == sizeof(out_features);
}

bool IcdClient::run_triangle_test(u64 physical_device, TriangleTestPayload& out_result) {
    out_result = TriangleTestPayload{};
    u32 written = 0;
    return query(Op::RunTriangleTest, &physical_device, sizeof(physical_device), &out_result, sizeof(out_result), &written) &&
           written == sizeof(out_result);
}

bool IcdClient::map_memory(u32 flags, u64 size, u32& out_id, u64& out_guest_addr) {
    out_id = 0;
    out_guest_addr = 0;
    if (!connected() || !escape_ || !size || size > kMaxMemoryMapBytes) return false;
    Escape e{};
    e.magic = Escape::kMagic;
    e.op = Escape::MapMemoryFd;
    e.a = 0;
    e.b = flags;
    e.p = size;
    if (escape_(e) != 0 || !e.b || !e.p) return false;
    out_id = e.b;
    out_guest_addr = e.p;
    return true;
}

bool IcdClient::submit(const Command& cmd, const void* bytes) {
    if (!connected() || !ring_.try_write(cmd, bytes)) return false;
    if (__atomic_load_n(&header_->sleeping, __ATOMIC_ACQUIRE) != 0) {
        Escape e{};
        e.magic = Escape::kMagic;
        e.op = Escape::Wake;
        (void)escape_(e);
    }
    return true;
}

bool IcdClient::wait(u32 serial, u32 timeout_ms) {
    if (!connected() || !escape_) return false;
    const u32 seen = __atomic_load_n(&header_->completed, __ATOMIC_ACQUIRE);
    if (static_cast<i32>(seen - serial) >= 0) return true;
    Escape e{};
    e.magic = Escape::kMagic;
    e.op = Escape::Wait;
    e.a = serial;
    e.b = timeout_ms;
    return escape_(e) == 0;
}

}  // namespace pntvk
