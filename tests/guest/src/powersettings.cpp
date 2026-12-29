// Power settings, whose first value comes when a program begins to watch them.
#include <windows.h>
#include <powrprof.h>

#include <cstdio>

struct Setting {
    const char* what;
    GUID guid;
    HANDLE came;
    DWORD bytes, value;
};

// DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS and DEVICE_NOTIFY_CALLBACK, which this compiler's headers lack.
struct Subscribe {
    ULONG(CALLBACK* callback)(void* context, ULONG type, void* data);
    void* context;
};
constexpr DWORD kNotifyCallback = 2;

static ULONG CALLBACK heard(void* context, ULONG type, void* data) {
    auto* s = static_cast<Setting*>(context);
    auto* p = static_cast<POWERBROADCAST_SETTING*>(data);
    if (type != PBT_POWERSETTINGCHANGE || !IsEqualGUID(p->PowerSetting, s->guid)) return 0;
    s->bytes = p->DataLength;
    s->value = p->DataLength >= sizeof(DWORD) ? *reinterpret_cast<DWORD*>(p->Data) : 99;
    SetEvent(s->came);
    return 0;
}

int main() {
    Setting settings[] = {
        {"power source", {0x5D3E9A59, 0xE9D5, 0x4B00, {0xA6, 0xBD, 0xFF, 0x34, 0xFF, 0x51, 0x65, 0x48}}, nullptr, 0, 0},
        {"battery left", {0xA7AD8041, 0xB45A, 0x4CAE, {0x87, 0xA3, 0xEE, 0xCB, 0xB4, 0x68, 0xA9, 0xE1}}, nullptr, 0, 0},
        {"battery saver", {0xE00958C0, 0xC213, 0x4ACE, {0xAC, 0x77, 0xFE, 0xCC, 0xED, 0x2E, 0xEE, 0xA5}}, nullptr, 0, 0},
        {"display", {0x6FE69556, 0x704A, 0x47A0, {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}}, nullptr, 0, 0},
        {"monitor", {0x02731015, 0x4510, 0x4526, {0x99, 0xE6, 0xE5, 0xA1, 0x7E, 0xBD, 0x1A, 0xEA}}, nullptr, 0, 0},
        {"standby", {0xE1233993, 0xEAA4, 0x470F, {0x9D, 0xE7, 0xA3, 0x51, 0xC1, 0xB6, 0xFB, 0x71}}, nullptr, 0, 0},
        {"session's display", {0x2B84C20E, 0xAD23, 0x4DDF, {0x93, 0xDB, 0x05, 0xFF, 0xBD, 0x7E, 0xFC, 0xA5}}, nullptr, 0, 0},
    };
    for (Setting& s : settings) {
        s.came = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Subscribe to{heard, &s};
        HPOWERNOTIFY watch = nullptr;
        const DWORD error = PowerSettingRegisterNotification(&s.guid, kNotifyCallback, &to, &watch);
        const bool came = WaitForSingleObject(s.came, 2000) == WAIT_OBJECT_0;
        printf("%s: %lu, ", s.what, error);
        if (came) printf("%lu bytes, %lu\n", s.bytes, s.value);
        else printf("nothing heard\n");
        if (watch) PowerSettingUnregisterNotification(watch);
    }
}
