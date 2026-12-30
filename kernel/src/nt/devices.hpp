// The devices that programs are told of (nt/devices.cpp).
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../nt.hpp"
#include "../registry.hpp"

namespace pn {

struct ListedDevice {
    std::u16string id;                                      // below Enum, such as ROOT\DISK\0000
    std::u16string cls;                                     // its class, a GUID in braces; none for the root of the tree
    std::vector<std::pair<const char16_t*, std::u16string>> values, driver;  // of its key and of its driver's, all text
    std::u16string driver_key;                              // {class}\0000
    std::u16string parent;                                  // the id of what it is below in the tree; none for the root
    bool operator==(const ListedDevice& d) const { return id == d.id && driver_key == d.driver_key; }
};
using Devices = std::shared_ptr<const std::vector<ListedDevice>>;
// As they were when this program last looked: it looks again when it asks for the list, or for a scan.
Devices listed_devices();
bool has_devices(const std::u16string& cls);  // whether there may be some of this class, without looking

// The Plug and Play manager's requests, \Device\DeviceApi\CMApi.
NTSTATUS cmapi_ioctl(u32 code, u64 in, u32 in_len, u64 out, u32 out_len, u64& info);

}  // namespace pn
