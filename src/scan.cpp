// Asks the USB hubs of Windows what is plugged in. It only reads, and needs no administrator.
#include <windows.h>
#include <initguid.h>
#include <winioctl.h>
#include <usbiodef.h>
#include <usbioctl.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devpkey.h>

#include <algorithm>
#include <map>
#include <memory>

#include "usb.h"

namespace slowport {
namespace {

struct HandleCloser { void operator()(HANDLE h) const { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
using Handle = std::unique_ptr<void, HandleCloser>;

Handle open(const std::wstring& path, DWORD access) {
    return Handle(CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
}
bool valid(const Handle& h) { return h.get() != INVALID_HANDLE_VALUE; }

template <class T>
bool ask(HANDLE h, DWORD code, T& inOut) {
    DWORD got = 0;
    return DeviceIoControl(h, code, &inOut, sizeof inOut, &inOut, sizeof inOut, &got, nullptr) != 0;
}

std::wstring property(DEVINST device, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    ULONG size = 0;
    if (CM_Get_DevNode_PropertyW(device, &key, &type, nullptr, &size, 0) != CR_BUFFER_SMALL || type != DEVPROP_TYPE_STRING) return L"";
    std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
    size = static_cast<ULONG>(value.size() * sizeof(wchar_t));
    if (CM_Get_DevNode_PropertyW(device, &key, &type, reinterpret_cast<PBYTE>(value.data()), &size, 0) != CR_SUCCESS) return L"";
    value.resize(wcslen(value.c_str()));
    while (!value.empty() && value.back() == L' ') value.pop_back();
    return value;
}

struct Interface { std::wstring path; DEVINST device; };

std::vector<Interface> interfaces(const GUID& kind) {
    std::vector<Interface> found;
    HDEVINFO set = SetupDiGetClassDevsW(&kind, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return found;
    SP_DEVICE_INTERFACE_DATA one{sizeof one};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &kind, i, &one); i++) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &one, nullptr, 0, &size, nullptr);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<BYTE> buffer(size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof *detail;
        SP_DEVINFO_DATA info{sizeof info};
        if (SetupDiGetDeviceInterfaceDetailW(set, &one, detail, size, nullptr, &info)) found.push_back({detail->DevicePath, info.DevInst});
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

// Everything on USB, found by the "driver key" with which a hub names it
std::map<std::wstring, DEVINST> devicesByDriver() {
    std::map<std::wstring, DEVINST> found;
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return found;
    SP_DEVINFO_DATA info{sizeof info};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); i++) {
        const auto driver = property(info.DevInst, DEVPKEY_Device_Driver);
        if (!driver.empty()) found[driver] = info.DevInst;
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

// Which letters belong to which device: letter, disk number, disk, and up to the USB device
std::map<DEVINST, std::wstring> driveLetters() {
    std::map<DWORD, std::wstring> byDisk;
    const DWORD letters = GetLogicalDrives();
    for (wchar_t c = L'A'; c <= L'Z'; c++) {
        if (!(letters >> (c - L'A') & 1)) continue;
        const std::wstring root{c, L':', L'\\'};
        const UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED) continue;
        const Handle h = open(std::wstring(L"\\\\.\\") + c + L":", 0);
        STORAGE_DEVICE_NUMBER n{};
        DWORD got = 0;
        if (valid(h) && DeviceIoControl(h.get(), IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &n, sizeof n, &got, nullptr) && n.DeviceType == FILE_DEVICE_DISK) {
            auto& s = byDisk[n.DeviceNumber];
            s += (s.empty() ? L"" : L", ") + std::wstring{c, L':'};
        }
    }
    std::map<DEVINST, std::wstring> found;
    for (const auto& disk : interfaces(GUID_DEVINTERFACE_DISK)) {
        const Handle h = open(disk.path, 0);
        STORAGE_DEVICE_NUMBER n{};
        DWORD got = 0;
        if (!valid(h) || !DeviceIoControl(h.get(), IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &n, sizeof n, &got, nullptr)) continue;
        const auto it = byDisk.find(n.DeviceNumber);
        if (it == byDisk.end()) continue;
        DEVINST up = disk.device;
        for (int i = 0; i < 6 && CM_Get_Parent(&up, up, 0) == CR_SUCCESS; i++) found.emplace(up, it->second);
    }
    return found;
}

std::wstring driverKey(HANDLE hub, ULONG port) {
    alignas(USB_NODE_CONNECTION_DRIVERKEY_NAME) BYTE buffer[1024]{};
    auto* k = reinterpret_cast<USB_NODE_CONNECTION_DRIVERKEY_NAME*>(buffer);
    k->ConnectionIndex = port;
    DWORD got = 0;
    // One byte pair is kept, so that there is always an end
    if (!DeviceIoControl(hub, IOCTL_USB_GET_NODE_CONNECTION_DRIVERKEY_NAME, buffer, sizeof buffer - 2, buffer, sizeof buffer - 2, &got, nullptr)) return L"";
    return k->DriverKeyName;
}

Speed askBos(HANDLE hub, ULONG port) {
    alignas(USB_DESCRIPTOR_REQUEST) BYTE buffer[sizeof(USB_DESCRIPTOR_REQUEST) + 512]{};
    auto* r = reinterpret_cast<USB_DESCRIPTOR_REQUEST*>(buffer);
    r->ConnectionIndex = port;
    r->SetupPacket.wValue = 0x0F << 8;
    r->SetupPacket.wLength = 512;
    DWORD got = 0;
    if (!DeviceIoControl(hub, IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION, buffer, sizeof buffer, buffer, sizeof buffer, &got, nullptr)) return Unknown;
    const size_t head = FIELD_OFFSET(USB_DESCRIPTOR_REQUEST, Data);
    return got > head ? readBos(r->Data, got - head) : Unknown;
}

// A fast socket is two ports for Windows, a slow and a fast one, and each knows the other
bool hasFastCompanion(HANDLE hub, ULONG port) {
    alignas(USB_PORT_CONNECTOR_PROPERTIES) BYTE buffer[1024]{};
    auto* p = reinterpret_cast<USB_PORT_CONNECTOR_PROPERTIES*>(buffer);
    p->ConnectionIndex = port;
    DWORD got = 0;
    if (!DeviceIoControl(hub, IOCTL_USB_GET_PORT_CONNECTOR_PROPERTIES, buffer, sizeof buffer, buffer, sizeof buffer, &got, nullptr)) return false;
    return p->CompanionPortNumber != 0;
}

}  // namespace

std::vector<Device> scan() {
    std::vector<Device> all;
    std::map<DEVINST, int> hubs;      // which device is this hub
    std::vector<DEVINST> parents;     // the hub into which each device is plugged
    const auto drivers = devicesByDriver();
    const auto letters = driveLetters();

    for (const auto& hub : interfaces(GUID_DEVINTERFACE_USB_HUB)) {
        const Handle h = open(hub.path, GENERIC_WRITE);
        if (!valid(h)) continue;
        USB_NODE_INFORMATION node{};
        if (!ask(h.get(), IOCTL_USB_GET_NODE_INFORMATION, node)) continue;
        const ULONG ports = node.u.HubInformation.HubDescriptor.bNumberOfPorts;
        for (ULONG port = 1; port <= ports; port++) {
            alignas(USB_NODE_CONNECTION_INFORMATION_EX) BYTE buffer[sizeof(USB_NODE_CONNECTION_INFORMATION_EX) + 32 * sizeof(USB_PIPE_INFO)]{};
            auto* c = reinterpret_cast<USB_NODE_CONNECTION_INFORMATION_EX*>(buffer);
            c->ConnectionIndex = port;
            DWORD got = 0;
            if (!DeviceIoControl(h.get(), IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX, buffer, sizeof buffer, buffer, sizeof buffer, &got, nullptr)) continue;
            if (c->ConnectionStatus == NoDeviceConnected || c->DeviceDescriptor.idVendor == 0) continue;

            USB_NODE_CONNECTION_INFORMATION_EX_V2 v2{};
            v2.ConnectionIndex = port;
            v2.Length = sizeof v2;
            v2.SupportedUsbProtocols.Usb300 = 1;
            const bool known = ask(h.get(), IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2, v2);

            Device d;
            d.port = static_cast<int>(port);
            d.vendor = c->DeviceDescriptor.idVendor;
            d.product = c->DeviceDescriptor.idProduct;
            d.hub = c->DeviceIsHub != 0;
            d.now = c->Speed == UsbLowSpeed ? Low : c->Speed == UsbFullSpeed ? Full : c->Speed == UsbHighSpeed ? High : Super;
            if (known && v2.Flags.DeviceIsOperatingAtSuperSpeedOrHigher) d.now = Super;
            if (known && v2.Flags.DeviceIsOperatingAtSuperSpeedPlusOrHigher) d.now = SuperPlus;
            d.can = d.now;
            if (known && v2.Flags.DeviceIsSuperSpeedCapableOrHigher) d.can = std::max(d.can, Super);
            if (known && v2.Flags.DeviceIsSuperSpeedPlusCapableOrHigher) d.can = std::max(d.can, SuperPlus);
            // Only devices that say they have this list are asked for it. Old ones can stumble over the question
            if (c->DeviceDescriptor.bcdUSB >= 0x0201 && d.now >= High) d.can = std::max(d.can, askBos(h.get(), port));
            const bool fast = d.now >= Super || (known && v2.SupportedUsbProtocols.Usb300) || hasFastCompanion(h.get(), port);
            d.portCan = fast ? std::max(Super, d.now) : known ? High : Unknown;

            const auto it = drivers.find(driverKey(h.get(), port));
            if (it != drivers.end()) {
                d.name = property(it->second, DEVPKEY_Device_BusReportedDeviceDesc);
                const auto plain = property(it->second, DEVPKEY_Device_FriendlyName);
                if (d.name.empty()) d.name = plain.empty() ? property(it->second, DEVPKEY_Device_DeviceDesc) : plain;
                const auto letter = letters.find(it->second);
                if (letter != letters.end() && !d.hub) d.drives = letter->second;
                if (d.hub) hubs[it->second] = static_cast<int>(all.size());
            }
            if (d.name.empty()) {
                wchar_t id[32];
                swprintf_s(id, L"USB %04X:%04X", d.vendor, d.product);
                d.name = id;
            }
            all.push_back(d);
            parents.push_back(hub.device);
        }
    }
    for (size_t i = 0; i < all.size(); i++) {
        const auto it = hubs.find(parents[i]);
        if (it != hubs.end()) all[i].parent = it->second;
    }
    return all;
}

}  // namespace slowport
