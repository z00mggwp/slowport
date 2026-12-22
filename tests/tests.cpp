#include "../src/usb.h"

#include <cstdio>
#include <set>

using namespace slowport;
static int passed, failed;
static void check(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
    (ok ? passed : failed)++;
}
static Device make(const wchar_t* name, Speed now, Speed can, Speed port, int parent = -1, bool hub = false) {
    Device d;
    d.name = name; d.now = now; d.can = can; d.portCan = port; d.parent = parent; d.hub = hub;
    return d;
}
static Cause cause(std::vector<Device> all, size_t i = 0) { return judge(all, i).cause; }

int main() {
    check("a mouse is not slow", cause({make(L"Mouse", Low, Low, Super)}) == Cause::None);
    check("a fast disk at full speed", cause({make(L"Disk", Super, Super, Super)}) == Cause::None);
    check("a slow socket", cause({make(L"Disk", High, Super, High)}) == Cause::Port);
    check("a slow cable", cause({make(L"Disk", High, Super, Super)}) == Cause::Cable);
    check("nothing is known about the socket, so the cable is the first thing to try", cause({make(L"Disk", High, Super, Unknown)}) == Cause::Cable);
    check("a slow hub", cause({make(L"Hub", High, High, Super, -1, true), make(L"Disk", High, Super, High, 0)}, 1) == Cause::Hub);
    const std::vector<Device> chain{make(L"Hub", High, Super, Super, -1, true), make(L"Disk", High, Super, High, 0), make(L"Mouse", Full, Full, High, 0)};
    check("a fast hub on a bad cable", cause(chain, 0) == Cause::Cable);
    check("and what is behind it", cause(chain, 1) == Cause::HubItself);
    check("but not a mouse behind it", cause(chain, 2) == Cause::None);
    const auto ten = judge({make(L"SSD", Super, SuperPlus, Super)}, 0);
    check("5 instead of 10 is not blamed on the cable, and not bad", ten.cause == Cause::Port && !ten.bad);
    check("an unknown speed is no reason to complain", cause({make(L"?", Unknown, Super, High)}) == Cause::None);

    // As a USB 3 disk sends it: USB 2 extension, SuperSpeed
    const uint8_t disk[] = {5, 0x0F, 22, 0, 2, 7, 0x10, 2, 2, 0, 0, 0, 10, 0x10, 3, 0, 0x0E, 0, 1, 10, 0xFF, 7};
    check("what a USB 3 disk can do", readBos(disk, sizeof disk) == Super);
    const uint8_t two[] = {5, 0x0F, 12, 0, 1, 7, 0x10, 2, 2, 0, 0, 0};
    check("a USB 2.1 device", readBos(two, sizeof two) == High);
    const uint8_t plus[] = {5, 0x0F, 35, 0, 2, 10, 0x10, 3, 0, 0x0E, 0, 1, 10, 0xFF, 7, 20, 0x10, 0x0A, 0, 1, 0, 0, 0, 0, 0x11, 0, 0, 0x30, 0x40, 0x0A, 0, 0xB0, 0x40, 0x0A, 0};
    check("a USB 3.2 disk", readBos(plus, sizeof plus) == SuperPlus);
    bool calm = true;
    for (size_t n = 0; n <= sizeof plus; n++) calm = calm && readBos(plus, n) <= SuperPlus;
    for (int b = 0; b < 256; b++) for (size_t at = 0; at < sizeof plus; at++) { uint8_t c[sizeof plus]; std::copy(plus, plus + sizeof plus, c); c[at] = static_cast<uint8_t>(b); calm = calm && readBos(c, sizeof c) <= SuperPlus; }
    check("half and broken answers do no harm", calm && readBos(plus, 0) == Unknown);

    std::vector<Device> all{make(L"Mouse", Low, Low, High), make(L"Hub", High, High, High, -1, true), make(L"SSD", Super, SuperPlus, Super), make(L"Disk", High, Super, Super)};
    all[3].drives = L"E:";
    const auto o = order(all);
    check("the worst is first, and a good hub is not shown", o.size() == 3 && o[0] == 3 && o[1] == 2 && o[2] == 0);
    check("headlines", headline(all, Language::English) == L"2 devices are slower than they could be" && headline({all[0]}, Language::English) == L"Everything runs at full speed" &&
          headline({all[3]}, Language::Turkish) == L"1 aygıt olabileceğinden yavaş" && headline({}, Language::English) == L"No USB devices found");
    check("as text", asText(all).find("SLOW  Disk (E:)\n      480 Mbit/s of 5 Gbit/s\n") != std::string::npos);
    all[0].name = L"\"Mouse\"\\\x01 \u015f \xD83D\xDE00 \xD83D";
    const auto json = asJson(all);
    check("as JSON", json.find("\"\\\"Mouse\\\"\\\\\\u0001 \xC5\x9F \xF0\x9F\x98\x80 \xEF\xBF\xBD\"") != std::string::npos && json.find("\"cause\": \"cable\"") != std::string::npos && json.find("\"mbit\": 1.5") != std::string::npos);
    for (const char* k : {"allFine", "oneSlow", "manySlow", "nothing", "hint", "of", "fine", "watch", "language", "port", "hub", "hubItself", "cable", "open", "quit"})
        for (auto l : {Language::English, Language::Turkish}) if (text(k, l) == L"?") check(k, false);
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed != 0;
}
