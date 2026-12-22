// The window, the icon next to the clock and the command line.
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dbt.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <initguid.h>
#include <shellapi.h>
#include <usbiodef.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <thread>

#include "resource.h"
#include "usb.h"

using Microsoft::WRL::ComPtr;
using namespace slowport;

namespace {

constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT scannedMessage = WM_APP + 1, trayMessage = WM_APP + 2, showMessage = WM_APP + 3;
constexpr UINT_PTR settleTimer = 1;
constexpr float margin = 36, footer = 56;

D2D1_COLOR_F color(unsigned rgb) { return D2D1::ColorF(rgb); }

struct Colors { D2D1_COLOR_F paper, ink, muted, line, lane, metal, footer, red, amber, blue; };
const Colors day{color(0xFFFFFF), color(0x101B33), color(0x505B75), color(0xDFE4EE), color(0xD3DAE8), color(0x8792AB), color(0xEEF1F7), color(0xC81E33), color(0x9A5700), color(0x1650C4)};
const Colors night{color(0x111726), color(0xEEF2FB), color(0xA3AEC6), color(0x29324A), color(0x323D58), color(0x8A96B2), color(0x1A2236), color(0xFF7583), color(0xF2B04A), color(0x86AEFF)};
const auto white = color(0xFFFFFF), bandRed = color(0xB3182C), bandAmber = color(0x8F5000), bandBlue = color(0x1448B0);

bool darkApps() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

void check(HRESULT hr) { if (FAILED(hr)) throw hr; }

std::wstring identity(const Device& d) { return d.name + L"|" + std::to_wstring(d.vendor) + L"|" + std::to_wstring(d.product) + L"|" + std::to_wstring(d.port) + L"|" + std::to_wstring(d.parent); }

class Painter {
public:
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTextFormat> title, number, numberRight, name, body, small, smallRight, right, strong;

    Painter() {
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        title = format(34, DWRITE_FONT_WEIGHT_BOLD, true);
        number = format(27, DWRITE_FONT_WEIGHT_BOLD, true);
        numberRight = format(27, DWRITE_FONT_WEIGHT_NORMAL, true);
        name = format(18, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        body = format(15, DWRITE_FONT_WEIGHT_NORMAL);
        small = format(13.5f, DWRITE_FONT_WEIGHT_NORMAL);
        smallRight = format(13.5f, DWRITE_FONT_WEIGHT_NORMAL);
        right = format(17, DWRITE_FONT_WEIGHT_SEMI_BOLD, true);
        strong = format(15, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        for (auto* f : {numberRight.Get(), smallRight.Get(), right.Get()}) f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        for (auto* f : {name.Get(), right.Get()}) {
            f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            ComPtr<IDWriteInlineObject> dots;
            check(write->CreateEllipsisTrimmingSign(f, &dots));
            const DWRITE_TRIMMING cut{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            f->SetTrimming(&cut, dots.Get());
        }
    }

    ComPtr<IDWriteTextFormat> format(float size, DWRITE_FONT_WEIGHT weight, bool head = false) {
        ComPtr<IDWriteTextFormat> f;
        check(write->CreateTextFormat(head ? L"Bahnschrift" : L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f));
        return f;
    }

    // Draws, or only measures when there is no target. Gives back the height.
    float text(ID2D1RenderTarget* to, std::wstring_view s, IDWriteTextFormat* f, float x, float y, float width, D2D1_COLOR_F c, float* wide = nullptr) {
        ComPtr<IDWriteTextLayout> layout;
        check(write->CreateTextLayout(s.data(), static_cast<UINT32>(s.size()), f, std::max(width, 1.0f), 2000, &layout));
        DWRITE_TEXT_METRICS m{};
        check(layout->GetMetrics(&m));
        if (wide) *wide = m.widthIncludingTrailingWhitespace;
        if (to) {
            ComPtr<ID2D1SolidColorBrush> brush;
            check(to->CreateSolidColorBrush(c, &brush));
            to->DrawTextLayout({x, y}, layout.Get(), brush.Get());
        }
        return m.height;
    }

    void bar(ID2D1RenderTarget* to, float x, float y, float width, float height, float radius, D2D1_COLOR_F c) {
        ComPtr<ID2D1SolidColorBrush> brush;
        check(to->CreateSolidColorBrush(c, &brush));
        to->FillRoundedRectangle(D2D1::RoundedRect({x, y, x + width, y + height}, radius, radius), brush.Get());
    }
};

struct View {
    std::vector<Device> devices;
    Language language = Language::English;
    bool watch = false, dark = false;
    float scroll = 0, content = 0;
    int focus = -1;  // 0 is the check box, 1 the language
    D2D1_RECT_F watchBox{}, languageBox{};

    // A plug, and a cable that has its color only as far as the speed goes. The length is true to scale.
    static void cable(Painter& p, ID2D1RenderTarget* to, const Colors& c, float x, float y, float width, float part, D2D1_COLOR_F speed) {
        p.bar(to, x, y + 3, 24, 22, 2, c.metal);
        p.bar(to, x + 6, y + 8, 5, 4, 0, c.paper);
        p.bar(to, x + 6, y + 16, 5, 4, 0, c.paper);
        p.bar(to, x + 21, y, 34, 28, 5, c.ink);
        const float from = x + 55, length = width - 55 - 16;
        p.bar(to, from, y + 9, length + 8, 10, 0, c.lane);
        p.bar(to, from, y + 9, std::max(4.0f, length * part), 10, 0, speed);
        p.bar(to, x + width - 16, y + 2, 16, 24, 5, c.lane);
        if (part >= 1) p.bar(to, x + width - 16, y + 2, 16, 24, 5, speed);
    }

    void draw(Painter& p, ID2D1RenderTarget* to, float width, float height) {
        const Colors& c = dark ? night : day;
        const bool turkish = language == Language::Turkish;
        to->Clear(c.paper);
        const float inner = width - 2 * margin;
        bool anySlow = false, anyBad = false;
        for (size_t i = 0; i < devices.size(); i++) {
            const Verdict v = judge(devices, i);
            anySlow = anySlow || v.slow();
            anyBad = anyBad || v.bad;
        }

        // The band says it all, readable from the other end of the room
        const float titleHeight = p.text(nullptr, headline(devices, language), p.title.Get(), 0, 0, inner, white);
        const float hintHeight = p.text(nullptr, text("hint", language), p.body.Get(), 0, 0, inner, white);
        const float band = 26 + titleHeight + 6 + hintHeight + 26;
        p.bar(to, 0, 0, width, band, 0, anyBad ? bandRed : anySlow ? bandAmber : bandBlue);
        p.text(to, headline(devices, language), p.title.Get(), margin, 26, inner, white);
        p.text(to, text("hint", language), p.body.Get(), margin, 26 + titleHeight + 6, inner, white);

        to->PushAxisAlignedClip({0, band, width, height - footer}, D2D1_ANTIALIAS_MODE_ALIASED);
        float y = band + 26 - scroll;
        bool fineTitle = false;
        for (size_t i : order(devices)) {
            const Device& d = devices[i];
            const Verdict v = judge(devices, i);
            const std::wstring label = d.name + (d.drives.empty() ? L"" : L"  (" + d.drives + L")");
            if (v.slow()) {
                const auto speed = v.bad ? c.red : c.amber;
                y += p.text(to, label, p.name.Get(), margin, y, inner, c.ink) + 8;
                p.text(to, turkish ? L"şu an" : L"now", p.small.Get(), margin, y, inner / 2, c.muted);
                y += p.text(to, turkish ? L"olabilecek" : L"possible", p.smallRight.Get(), margin + inner / 2, y, inner / 2, c.muted);
                p.text(to, speedText(d.now), p.number.Get(), margin, y, inner / 2, speed);
                y += p.text(to, speedText(d.can), p.numberRight.Get(), margin + inner / 2, y, inner / 2, c.ink) + 8;
                cable(p, to, c, margin, y, inner, static_cast<float>(d.now) / static_cast<float>(d.can), speed);
                y += 40;
                y += p.text(to, advice(devices, i, language), p.body.Get(), margin, y, std::min(inner, 640.0f), c.ink) + 38;
                continue;
            }
            if (!fineTitle && anySlow) y += p.text(to, text("fine", language), p.strong.Get(), margin, y, inner, c.muted) + 6;
            else if (fineTitle) p.bar(to, margin, y, inner, 1, 0, c.line);
            fineTitle = true;
            p.text(to, label, p.name.Get(), margin, y + 11, inner - 150, c.ink);
            p.text(to, speedText(d.now), p.right.Get(), margin + inner - 140, y + 12, 140, c.blue);
            y += 47;
        }
        content = y + scroll + 10;
        to->PopAxisAlignedClip();

        const float top = height - footer;
        p.bar(to, 0, top, width, footer, 0, c.footer);
        p.bar(to, margin, top + 18, 20, 20, 4, watch ? c.blue : c.muted);
        if (!watch) p.bar(to, margin + 2, top + 20, 16, 16, 2.5f, c.footer);
        else {
            ComPtr<ID2D1SolidColorBrush> tick;
            check(to->CreateSolidColorBrush(c.paper, &tick));
            to->DrawLine({margin + 5, top + 28.5f}, {margin + 8.8f, top + 32.3f}, tick.Get(), 2.2f);
            to->DrawLine({margin + 8.3f, top + 32.3f}, {margin + 15.3f, top + 23.8f}, tick.Get(), 2.2f);
        }
        float w = 0;
        const float h = p.text(to, text("watch", language), p.body.Get(), margin + 30, top + 18, inner, c.ink, &w);
        watchBox = {margin, top + 10, margin + 30 + w, top + 18 + h + 6};
        p.text(nullptr, text("language", language), p.strong.Get(), 0, 0, inner, c.ink, &w);
        p.text(to, text("language", language), p.strong.Get(), width - margin - w, top + 18, inner, c.blue);
        languageBox = {width - margin - w - 8, top + 10, width - margin + 8, top + 18 + h + 6};
        if (focus >= 0) {
            ComPtr<ID2D1SolidColorBrush> brush;
            check(to->CreateSolidColorBrush(c.ink, &brush));
            auto box = focus == 0 ? watchBox : languageBox;
            if (focus == 0) { box.left -= 6; box.right += 6; }
            to->DrawRoundedRectangle(D2D1::RoundedRect(box, 5, 5), brush.Get(), 2);
        }
    }
};

bool inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; }

bool autostart() { return RegGetValueW(HKEY_CURRENT_USER, runKey, L"slowport", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }

void setAutostart(bool on) {
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"slowport"); return; }
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    path = L"\"" + path + L"\" --tray";
    RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"slowport", REG_SZ, path.c_str(), static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)));
}

Language systemLanguage() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH ? Language::Turkish : Language::English; }

class App {
public:
    int run(bool hidden) {
        WNDCLASSEXW c{sizeof c};
        c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (m == WM_NCCREATE) {
                app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                app->window = h;
                SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            }
            return app ? app->message(m, w, l) : DefWindowProcW(h, m, w, l);
        };
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(IDI_APP));
        c.lpszClassName = L"slowport";
        RegisterClassExW(&c);
        view.language = systemLanguage();
        view.watch = autostart();
        look();
        const UINT dpi = GetDpiForSystem();
        CreateWindowExW(0, c.lpszClassName, L"slowport", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(820, dpi, 96), MulDiv(720, dpi, 96), nullptr, nullptr, c.hInstance, this);
        if (!window) return 1;
        look();
        DEV_BROADCAST_DEVICEINTERFACE_W filter{sizeof filter, DBT_DEVTYP_DEVICEINTERFACE};
        for (const GUID& kind : {GUID_DEVINTERFACE_USB_DEVICE, GUID_DEVINTERFACE_USB_HUB}) {
            filter.dbcc_classguid = kind;
            RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        }
        taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        tray(NIM_ADD);
        rescan();
        if (!hidden) show();
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        return 0;
    }

private:
    HWND window = nullptr;
    Painter painter;
    ComPtr<ID2D1HwndRenderTarget> target;
    View view;
    bool scanning = false, again = false, first = true;
    std::set<std::wstring> known;
    UINT taskbarCreated = 0;

    // The title bar follows the light or dark apps of Windows, like the page
    void look() {
        view.dark = darkApps();
        if (!window) return;
        const BOOL on = view.dark;
        DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
        InvalidateRect(window, nullptr, FALSE);
    }

    void show() {
        ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
    }

    void tray(DWORD what, const std::wstring& alert = L"", const std::wstring& alertText = L"") {
        NOTIFYICONDATAW n{sizeof n};
        n.hWnd = window;
        n.uID = 1;
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        n.uCallbackMessage = trayMessage;
        n.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        wcsncpy_s(n.szTip, (L"slowport: " + headline(view.devices, view.language)).c_str(), _TRUNCATE);
        if (!alert.empty()) {
            n.uFlags |= NIF_INFO;
            n.dwInfoFlags = NIIF_WARNING;
            wcsncpy_s(n.szInfoTitle, alert.c_str(), _TRUNCATE);
            wcsncpy_s(n.szInfo, alertText.c_str(), _TRUNCATE);
        }
        Shell_NotifyIconW(what, &n);
    }

    // Asking can take a while when a disk wakes up, so the window does not wait for it
    void rescan() {
        if (scanning) { again = true; return; }
        scanning = true;
        std::thread([h = window] {
            auto* found = new std::vector<Device>(scan());
            if (!PostMessageW(h, scannedMessage, 0, reinterpret_cast<LPARAM>(found))) delete found;
        }).detach();
    }

    void scanned(std::vector<Device>* found) {
        view.devices = std::move(*found);
        delete found;
        scanning = false;
        std::set<std::wstring> now;
        std::wstring alert, alertText;
        for (size_t i = 0; i < view.devices.size(); i++) {
            const auto& d = view.devices[i];
            now.insert(identity(d));
            if (!first && judge(view.devices, i).bad && !known.count(identity(d)) && alert.empty()) {
                alert = d.name + L": " + std::wstring(speedText(d.now)).append(text("of", view.language)) + speedText(d.can);
                alertText = advice(view.devices, i, view.language);
            }
        }
        known = std::move(now);
        first = false;
        tray(NIM_MODIFY, IsWindowVisible(window) ? L"" : alert, alertText);
        SetWindowTextW(window, (headline(view.devices, view.language) + L" - slowport").c_str());
        InvalidateRect(window, nullptr, FALSE);
        if (again) { again = false; rescan(); }
    }

    void press(int what) {
        if (what == 0) {
            setAutostart(!view.watch);
            view.watch = autostart();
        } else {
            view.language = view.language == Language::Turkish ? Language::English : Language::Turkish;
            tray(NIM_MODIFY);
            SetWindowTextW(window, (headline(view.devices, view.language) + L" - slowport").c_str());
        }
        InvalidateRect(window, nullptr, FALSE);
    }

    void scrollBy(float by) {
        RECT r;
        GetClientRect(window, &r);
        const float height = static_cast<float>(r.bottom) * 96 / static_cast<float>(GetDpiForWindow(window));
        view.scroll = std::clamp(view.scroll + by, 0.0f, std::max(0.0f, view.content - (height - footer)));
        InvalidateRect(window, nullptr, FALSE);
    }

    void paint() {
        PAINTSTRUCT ps;
        BeginPaint(window, &ps);
        RECT r;
        GetClientRect(window, &r);
        const D2D1_SIZE_U size{static_cast<UINT32>(r.right), static_cast<UINT32>(r.bottom)};
        const float dpi = static_cast<float>(GetDpiForWindow(window));
        if (size.width && size.height) {
            if (!target) check(painter.d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(window, size), &target));
            target->Resize(size);
            target->SetDpi(dpi, dpi);
            target->BeginDraw();
            view.draw(painter, target.Get(), static_cast<float>(size.width) * 96 / dpi, static_cast<float>(size.height) * 96 / dpi);
            if (target->EndDraw() == D2DERR_RECREATE_TARGET) { target.Reset(); InvalidateRect(window, nullptr, FALSE); }
        }
        EndPaint(window, &ps);
    }

    LRESULT message(UINT m, WPARAM w, LPARAM l) {
        const auto dip = [&](int v) { return static_cast<float>(v) * 96 / static_cast<float>(GetDpiForWindow(window)); };
        if (m == taskbarCreated && m != 0) { tray(NIM_ADD); return 0; }
        switch (m) {
            case WM_PAINT: paint(); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_SIZE: scrollBy(0); return 0;
            case WM_SETTINGCHANGE: look(); return 0;
            case WM_DPICHANGED: {
                const auto* r = reinterpret_cast<const RECT*>(l);
                SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            case WM_GETMINMAXINFO: {
                const int dpi = static_cast<int>(GetDpiForWindow(window));
                reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(600, dpi, 96), MulDiv(400, dpi, 96)};
                return 0;
            }
            case WM_MOUSEWHEEL: scrollBy(static_cast<float>(-GET_WHEEL_DELTA_WPARAM(w)) * 0.6f); return 0;
            case WM_LBUTTONUP: {
                const float x = dip(GET_X_LPARAM(l)), y = dip(GET_Y_LPARAM(l));
                view.focus = -1;
                if (inside(view.watchBox, x, y)) press(0);
                else if (inside(view.languageBox, x, y)) press(1);
                return 0;
            }
            case WM_SETCURSOR:
                if (LOWORD(l) == HTCLIENT) {
                    POINT p;
                    GetCursorPos(&p);
                    ScreenToClient(window, &p);
                    const bool hand = inside(view.watchBox, dip(p.x), dip(p.y)) || inside(view.languageBox, dip(p.x), dip(p.y));
                    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                break;
            case WM_KEYDOWN:
                if (w == VK_TAB) { view.focus = (view.focus + 1) % 2; InvalidateRect(window, nullptr, FALSE); }
                else if ((w == VK_SPACE || w == VK_RETURN) && view.focus >= 0) press(view.focus);
                else if (w == VK_F5) rescan();
                else if (w == VK_DOWN || w == VK_NEXT) scrollBy(w == VK_DOWN ? 60.0f : 300.0f);
                else if (w == VK_UP || w == VK_PRIOR) scrollBy(w == VK_UP ? -60.0f : -300.0f);
                return 0;
            case WM_DEVICECHANGE:
                // One plug is many messages, and drive letters come last
                SetTimer(window, settleTimer, 900, nullptr);
                return TRUE;
            case WM_TIMER:
                KillTimer(window, settleTimer);
                rescan();
                return 0;
            case scannedMessage: scanned(reinterpret_cast<std::vector<Device>*>(l)); return 0;
            case showMessage: show(); return 0;
            case trayMessage:
                if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == NIN_BALLOONUSERCLICK) show();
                if (LOWORD(l) == WM_RBUTTONUP) {
                    HMENU menu = CreatePopupMenu();
                    AppendMenuW(menu, MF_STRING, 1, std::wstring(text("open", view.language)).c_str());
                    AppendMenuW(menu, MF_STRING, 2, std::wstring(text("quit", view.language)).c_str());
                    POINT p;
                    GetCursorPos(&p);
                    SetForegroundWindow(window);
                    const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, window, nullptr);
                    DestroyMenu(menu);
                    if (chosen == 1) show();
                    if (chosen == 2) DestroyWindow(window);
                }
                return 0;
            case WM_CLOSE:
                if (view.watch) ShowWindow(window, SW_HIDE);
                else DestroyWindow(window);
                return 0;
            case WM_DESTROY:
                tray(NIM_DELETE);
                PostQuitMessage(0);
                return 0;
            default: break;
        }
        return DefWindowProcW(window, m, w, l);
    }
};

std::vector<Device> example() {
    auto make = [](const wchar_t* name, Speed now, Speed can, Speed port, const wchar_t* drives = L"", int parent = -1) {
        Device d;
        d.name = name; d.now = now; d.can = can; d.portCan = port; d.drives = drives; d.parent = parent;
        return d;
    };
    return {make(L"Portable SSD", High, Super, Super, L"E:"), make(L"Backup disk", High, Super, High, L"F:"), make(L"Camera", Super, Super, Super), make(L"USB stick", High, High, Super, L"G:"),
            make(L"Keyboard", Full, Full, High), make(L"Mouse", Full, Full, High)};
}

// Draws the window into a file. The pictures use invented devices, and "real" uses the ones that are here.
int picture(const wchar_t* path, const wchar_t* which) {
    Painter p;
    View v;
    const std::wstring_view kind = which;
    v.devices = kind == L"real" ? scan() : example();
    v.dark = kind == L"dark";
    if (kind == L"tr") v.language = Language::Turkish;
    if (kind == L"fine") v.devices.erase(v.devices.begin(), v.devices.begin() + 2);
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> to;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    constexpr UINT width = 820, height = 640;
    check(wic->CreateBitmap(width * 2, height * 2, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    check(p.d2d->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 192, 192), &to));
    to->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    to->BeginDraw();
    v.draw(p, to.Get(), width, height);
    check(to->EndDraw());
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromFilename(path, GENERIC_WRITE));
    check(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->WriteSource(bitmap.Get(), nullptr));
    check(frame->Commit());
    check(encoder->Commit());
    return 0;
}

void print(const std::string& s) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || GetFileType(out) == FILE_TYPE_UNKNOWN) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    DWORD mode = 0, done = 0;
    if (GetConsoleMode(out, &mode)) {
        std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), wide.data(), static_cast<int>(wide.size()));
        wide.insert(0, L"\n");
        WriteConsoleW(out, wide.data(), static_cast<DWORD>(wide.size()), &done, nullptr);
    } else WriteFile(out, s.data(), static_cast<DWORD>(s.size()), &done, nullptr);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::wstring_view first = count > 1 ? args[1] : L"";
    try {
        if (first == L"--picture" && count > 3) return picture(args[2], args[3]);
        if (first == L"--list" || first == L"--json") {
            const auto all = scan();
            print(first == L"--json" ? asJson(all) : asText(all));
            bool bad = false;
            for (size_t i = 0; i < all.size(); i++) bad = bad || judge(all, i).bad;
            return bad ? 1 : 0;
        }
        if (first != L"" && first != L"--tray") {
            print("slowport          open the window\nslowport --tray   start next to the clock and warn\nslowport --list   print what is slow; the exit code is 1 if something runs at a tenth of its speed\nslowport --json   everything, as JSON\n");
            return first == L"--help" ? 0 : 2;
        }
        // One is enough
        CreateMutexW(nullptr, FALSE, L"slowport-one");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (HWND other = FindWindowW(L"slowport", nullptr)) {
                AllowSetForegroundWindow(ASFW_ANY);
                PostMessageW(other, showMessage, 0, 0);
            }
            return 0;
        }
        return App().run(first == L"--tray");
    } catch (HRESULT hr) {
        wchar_t what[64];
        swprintf_s(what, L"Windows could not draw the window (0x%08lX)", static_cast<unsigned long>(hr));
        print(toUtf8(what) + "\n");
        return 3;
    }
}
