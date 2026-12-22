#include "usb.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace slowport {

Verdict judge(const std::vector<Device>& all, size_t which) {
    const Device& d = all[which];
    Verdict v;
    if (d.now == Unknown || d.can <= d.now) return v;
    v.bad = d.now < Super && d.can >= Super;
    const Device* hub = d.parent >= 0 ? &all[static_cast<size_t>(d.parent)] : nullptr;
    // A fast hub in a slow socket makes everything behind it slow
    if (hub && hub->can > hub->now && hub->now <= d.now) v.cause = Cause::HubItself;
    else if (d.portCan != Unknown && d.portCan <= d.now) v.cause = hub ? Cause::Hub : Cause::Port;
    // The socket could do more and the device too, so it is what is between them.
    // Windows does not say whether a fast socket does 5 or 10, so that is not blamed on a cable.
    else if (v.bad) v.cause = Cause::Cable;
    else v.cause = hub ? Cause::Hub : Cause::Port;
    return v;
}

Speed readBos(const uint8_t* data, size_t size) {
    if (size < 5 || data[1] != 0x0F) return Unknown;
    const size_t total = std::min(size, static_cast<size_t>(data[2] | data[3] << 8));
    Speed best = High;  // whoever has this list knows at least USB 2.01
    for (size_t at = data[0]; at + 3 <= total;) {
        const size_t length = data[at];
        if (length < 3 || at + length > total) break;
        if (data[at + 1] == 0x10) {
            const uint8_t type = data[at + 2];
            if (type == 0x03 && length >= 10 && (data[at + 4] & 0x08)) best = std::max(best, Super);
            if (type == 0x0A && length >= 12) best = std::max(best, SuperPlus);
        }
        at += length;
    }
    return best;
}

std::wstring speedText(Speed speed) {
    switch (speed) {
        case Low: return L"1.5 Mbit/s";
        case Full: return L"12 Mbit/s";
        case High: return L"480 Mbit/s";
        case Super: return L"5 Gbit/s";
        case SuperPlus: return L"10 Gbit/s";
        default: return L"?";
    }
}

namespace {
struct Text { std::string_view key; std::wstring_view en, tr; };
constexpr Text texts[] = {
    {"allFine", L"Everything runs at full speed", L"Her şey tam hızda çalışıyor"},
    {"oneSlow", L"1 device is slower than it could be", L"1 aygıt olabileceğinden yavaş"},
    {"manySlow", L" devices are slower than they could be", L" aygıt olabileceğinden yavaş"},
    {"nothing", L"No USB devices found", L"USB aygıtı bulunamadı"},
    {"hint", L"Plug something in or out, and this changes by itself.", L"Bir şey tak ya da çıkar, burası kendiliğinden değişir."},
    {"of", L" of ", L" / "},
    {"fine", L"As fast as they can be", L"Olabildiğince hızlı"},
    {"watch", L"Start with Windows and warn me", L"Windows ile başlat ve beni uyar"},
    {"language", L"Türkçe", L"English"},
    {"port", L"This socket is the brake. Plug it into a faster one: they are often blue or marked SS, 5, 10 or 20.",
             L"Fren bu yuva. Daha hızlı bir yuvaya tak: çoğu mavidir ya da SS, 5, 10 veya 20 yazar."},
    {"hub", L"The hub is the brake. Plug this straight into the computer, or use a faster hub.",
            L"Fren hub. Bunu doğrudan bilgisayara tak ya da daha hızlı bir hub kullan."},
    {"hubItself", L"The hub it is plugged into runs too slowly itself. Fix that one first.",
                  L"Takılı olduğu hub'ın kendisi yavaş çalışıyor. Önce onu düzelt."},
    {"cable", L"The socket is fast, and so is the device. Try another cable, many USB-C cables only do 480 Mbit/s. Then push the plug all the way in.",
              L"Yuva hızlı, aygıt da hızlı. Başka bir kablo dene, birçok USB-C kablo yalnızca 480 Mbit/s taşır. Sonra fişi sonuna kadar it."},
    {"open", L"Open", L"Aç"},
    {"quit", L"Quit", L"Çık"},
};
}  // namespace

std::wstring_view text(std::string_view key, Language language) {
    for (const auto& t : texts)
        if (t.key == key) return language == Language::Turkish ? t.tr : t.en;
    return L"?";
}

std::wstring headline(const std::vector<Device>& all, Language language) {
    if (all.empty()) return std::wstring(text("nothing", language));
    size_t slow = 0;
    for (size_t i = 0; i < all.size(); i++) slow += judge(all, i).slow();
    if (slow == 0) return std::wstring(text("allFine", language));
    if (slow == 1) return std::wstring(text("oneSlow", language));
    return std::to_wstring(slow).append(text("manySlow", language));
}

std::wstring advice(const std::vector<Device>& all, size_t which, Language language) {
    switch (judge(all, which).cause) {
        case Cause::Port: return std::wstring(text("port", language));
        case Cause::Hub: return std::wstring(text("hub", language));
        case Cause::HubItself: return std::wstring(text("hubItself", language));
        case Cause::Cable: return std::wstring(text("cable", language));
        default: return L"";
    }
}

std::vector<size_t> order(const std::vector<Device>& all) {
    std::vector<size_t> shown;
    for (size_t i = 0; i < all.size(); i++)
        if (!all[i].hub || judge(all, i).slow()) shown.push_back(i);
    std::stable_sort(shown.begin(), shown.end(), [&](size_t a, size_t b) {
        auto rank = [&](size_t i) { const auto v = judge(all, i); return v.bad ? 0 : v.slow() ? 1 : 2; };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return all[a].now > all[b].now;
    });
    return shown;
}

std::string toUtf8(std::wstring_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        uint32_t c = static_cast<uint16_t>(s[i]);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && (s[i + 1] & 0xFC00) == 0xDC00) c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint16_t>(s[++i]) - 0xDC00);
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
        else { out += static_cast<char>(0xF0 | c >> 18); out += static_cast<char>(0x80 | (c >> 12 & 63)); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
    }
    return out;
}

std::string asText(const std::vector<Device>& all) {
    std::string out = toUtf8(headline(all, Language::English)) + "\n";
    for (size_t i : order(all)) {
        const auto& d = all[i];
        const auto v = judge(all, i);
        out += "\n" + std::string(v.slow() ? "SLOW  " : "ok    ") + toUtf8(d.name) + (d.drives.empty() ? "" : " (" + toUtf8(d.drives) + ")") + "\n      " + toUtf8(speedText(d.now));
        if (v.slow()) out += " of " + toUtf8(speedText(d.can)) + "\n      " + toUtf8(advice(all, i, Language::English));
        out += "\n";
    }
    return out;
}

std::string asJson(const std::vector<Device>& all) {
    auto quoted = [](std::wstring_view s) {
        std::string q = "\"";
        for (char c : toUtf8(s)) {
            if (c == '"' || c == '\\') { q += '\\'; q += c; }
            else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); q += b; }
            else q += c;
        }
        return q + "\"";
    };
    auto mbit = [](Speed s) { return s == Unknown ? std::string("null") : s == Low ? std::string("1.5") : std::to_string(static_cast<int>(s)); };
    static const char* causes[] = {"null", "\"port\"", "\"hub\"", "\"hub-itself\"", "\"cable\""};
    std::string out = "[";
    for (size_t i = 0; i < all.size(); i++) {
        const auto& d = all[i];
        const auto v = judge(all, i);
        char id[16];
        std::snprintf(id, sizeof id, "%04x:%04x", d.vendor, d.product);
        out += std::string(i ? "," : "") + "\n  {\"name\": " + quoted(d.name) + ", \"id\": \"" + id + "\", \"drives\": " + quoted(d.drives) + ", \"hub\": " + (d.hub ? "true" : "false") +
               ", \"port\": " + std::to_string(d.port) + ", \"behind\": " + (d.parent < 0 ? "null" : std::to_string(d.parent)) + ", \"mbit\": " + mbit(d.now) + ", \"canMbit\": " + mbit(d.can) +
               ", \"portMbit\": " + mbit(d.portCan) + ", \"slow\": " + (v.slow() ? "true" : "false") + ", \"cause\": " + causes[static_cast<int>(v.cause)] + "}";
    }
    return out + "\n]\n";
}

}  // namespace slowport
