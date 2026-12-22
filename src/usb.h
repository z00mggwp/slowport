// What slowport knows about a device, and what it thinks about it. No Windows calls in here.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace slowport {

// Megabits per second, as they are printed on the box. 0 is unknown.
enum Speed : int { Unknown = 0, Low = 1, Full = 12, High = 480, Super = 5000, SuperPlus = 10000 };

struct Device {
    std::wstring name;
    std::wstring drives;      // "E:, F:"
    uint16_t vendor = 0, product = 0;
    int port = 0;
    Speed now = Unknown;      // what it runs at
    Speed can = Unknown;      // what the device says it can do
    Speed portCan = Unknown;  // what the socket can do
    bool hub = false;
    int parent = -1;          // the hub it is plugged into, or -1 for the computer itself
};

enum class Cause { None, Port, Hub, HubItself, Cable };

struct Verdict {
    Cause cause = Cause::None;
    bool slow() const { return cause != Cause::None; }
    // 5 instead of 10 Gbit/s is a pity. 480 Mbit/s instead of 5 Gbit/s is a mistake
    bool bad = false;
};

Verdict judge(const std::vector<Device>& all, size_t which);

// Reads the "binary object store" in which a device lists what it can do.
// A USB 3 device has it even while it runs at the speed of USB 2.
Speed readBos(const uint8_t* data, size_t size);

enum class Language { English, Turkish };
std::wstring speedText(Speed speed);
std::wstring headline(const std::vector<Device>& all, Language language);
std::wstring advice(const std::vector<Device>& all, size_t which, Language language);
std::wstring_view text(std::string_view key, Language language);

// Slow ones first, then the fast ones. Hubs that are fine are left out.
std::vector<size_t> order(const std::vector<Device>& all);

std::string toUtf8(std::wstring_view s);
std::string asText(const std::vector<Device>& all);
std::string asJson(const std::vector<Device>& all);

std::vector<Device> scan();  // scan.cpp

}  // namespace slowport
