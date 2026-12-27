#include "icd_client.hpp"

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
