#pragma once
// What the D3DKMT handles of this process name: shared by dxgk.cpp and dxgk_work.cpp.
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include "../nt.hpp"
#include "../object.hpp"

namespace pn::win32k::dxgk {

struct Object;

// What a context of the later driver model has to do, in order.
struct Work {
    enum Kind { Commands, Signal, Tell, Wait } kind;
    std::vector<std::shared_ptr<Object>> fences;
    std::vector<u64> values;
    std::shared_ptr<pn::Event> event;  // Tell: this point is reached
    u64 start = 0;                     // Commands: where values[0] is written when it is their turn
    bool started = false;
};

struct Object {
    enum Type { Device, Context, Resource, Allocation, Fence, PagingQueue } type;
    // An allocation. d3d10warp.dll describes what it wants to the driver in this form.
    struct {
        u32 kind, width, height, depth, format, pitch, size, mips;
    } what = {};
    u64 memory = 0, size = 0;  // of a fence: where its value is
    bool owned = false;
    u32 pending = 0;  // of a context: work given to WARP's threads that is not done
    bool queued = false;     // a context of the later driver model, with
    std::deque<Work> work;
    std::vector<u32> parts;  // of a resource: its allocations
    ~Object();
};

extern std::mutex g_mu;
extern std::condition_variable g_work_done;  // or a fence went on
u32 add(std::shared_ptr<Object> o);
std::shared_ptr<Object> find(u32 h, Object::Type type);
bool drop(u32 h);

// The program has done the commands that a context started last.
void commands_done(const std::shared_ptr<Object>& context);
void signal(const std::shared_ptr<Object>& fence, u64 value);

}  // namespace pn::win32k::dxgk
