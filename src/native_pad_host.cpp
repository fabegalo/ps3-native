#include "native_pad_host.h"
#include <algorithm>
#include <array>
#include <cwchar>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <devpropdef.h>
#endif

namespace {
bool usb_path(std::wstring_view value, std::array<uint8_t, 8>& result) {
    const auto root = value.find(L"USBROOT(");
    if (root == value.npos || (root && value[root-1] != L'#')) return false;
    auto position = root + 8;
    const auto number = position;
    while (position < value.size() && value[position] >= L'0' && value[position] <= L'9') ++position;
    if (position == number || position == value.size() || value[position++] != L')') return false;
    std::array<uint8_t, 8> path{};
    unsigned depth = 0;
    while (position < value.size()) {
        if (value.substr(position, 5) != L"#USB(" || depth == 6) return false;
        position += 5;
        unsigned port = 0, digits = 0;
        while (position < value.size() && value[position] >= L'0' && value[position] <= L'9') {
            if (++digits > 3) return false;
            port = port * 10 + unsigned(value[position++] - L'0');
        }
        if (!digits || !port || port > 255 || position == value.size() || value[position++] != L')') return false;
        path[depth++] = uint8_t(port);
    }
    if (!depth) return false;
    result = path;
    return true;
}
#ifdef _WIN32
// Windows SDK devpkey.h: DEVPKEY_Device_LocationPaths (STRING_LIST).
const DEVPROPKEY location_paths = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0}},37};
bool usb_node(DEVINST node, uint16_t vendor, uint16_t product, DEVINST& physical_node, std::array<uint8_t,8>& path) {
    wchar_t expected[32];
    std::swprintf(expected, std::size(expected), L"USB\\VID_%04X&PID_%04X\\", vendor, product);
    for (unsigned depth=0; depth<16; ++depth) {
        wchar_t id[MAX_DEVICE_ID_LEN];
        if (CM_Get_Device_IDW(node,id,MAX_DEVICE_ID_LEN,0) != CR_SUCCESS) return false;
        if (_wcsnicmp(id,expected,std::wcslen(expected)) == 0) {
            DEVPROPTYPE type = 0;
            ULONG bytes = 0;
            if (CM_Get_DevNode_PropertyW(node,&location_paths,&type,nullptr,&bytes,0) != CR_BUFFER_SMALL ||
                type != DEVPROP_TYPE_STRING_LIST || bytes < 4 || bytes > 65536 || bytes % sizeof(wchar_t)) return false;
            std::vector<wchar_t> values(bytes/sizeof(wchar_t));
            if (CM_Get_DevNode_PropertyW(node,&location_paths,&type,reinterpret_cast<PBYTE>(values.data()),&bytes,0) != CR_SUCCESS ||
                type != DEVPROP_TYPE_STRING_LIST || bytes != values.size()*sizeof(wchar_t) || values.back()) return false;
            std::set<std::array<uint8_t,8>> routes;
            for (size_t offset=0; offset<values.size() && values[offset];) {
                const auto end=std::find(values.begin()+offset,values.end(),wchar_t(0));
                if (end == values.end()) return false;
                const std::wstring_view value(values.data()+offset,size_t(end-(values.begin()+offset)));
                if (value.find(L"USBROOT(") != value.npos) {
                    std::array<uint8_t,8> candidate;
                    if (!usb_path(value,candidate)) return false;
                    routes.insert(candidate);
                }
                offset=size_t(end-values.begin())+1;
            }
            if (routes.size()!=1) return false;
            physical_node=node; path=*routes.begin(); return true;
        }
        DEVINST parent;
        if (CM_Get_Parent(&parent,node,0) != CR_SUCCESS) return false;
        node=parent;
    }
    return false;
}
#endif
}

int ps3_native_pad_usb_route(uint16_t vendor, uint16_t product, uint8_t path[8]) {
    if (!vendor || !product || !path) return -1;
#ifdef _WIN32
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr,&count,sizeof(RAWINPUTDEVICELIST)) != 0 || count>1024) return -1;
    if (!count) return 0;
    std::vector<RAWINPUTDEVICELIST> devices(count);
    const UINT actual=GetRawInputDeviceList(devices.data(),&count,sizeof(RAWINPUTDEVICELIST));
    if (actual == UINT(-1) || actual>devices.size()) return -1;
    devices.resize(actual);
    std::set<std::pair<DEVINST,std::array<uint8_t,8>>> routes;
    wchar_t identity[32];
    std::swprintf(identity,std::size(identity),L"VID_%04X&PID_%04X",vendor,product);
    for (const auto& device:devices) {
        if (device.dwType != RIM_TYPEHID) continue;
        UINT length = 0;
        if (GetRawInputDeviceInfoW(device.hDevice,RIDI_DEVICENAME,nullptr,&length) == UINT(-1) || !length || length>32768) return -1;
        std::vector<wchar_t> name(length+1);
        if (GetRawInputDeviceInfoW(device.hDevice,RIDI_DEVICENAME,name.data(),&length) == UINT(-1) || length>=name.size()) return -1;
        std::wstring id(name.data());
        std::transform(id.begin(),id.end(),id.begin(),[](wchar_t c) { return c>=L'a' && c<=L'z' ? c-L'a'+L'A' : c; });
        if (id.find(identity) == id.npos || id.find(L"IG_") == id.npos) continue;
        const auto suffix=id.rfind(L"#{");
        if (id.substr(0,4)!=L"\\\\?\\" || suffix==id.npos) return -1;
        id=id.substr(4,suffix-4);
        std::replace(id.begin(),id.end(),L'#',L'\\');
        DEVINST node;
        if (CM_Locate_DevNodeW(&node,id.data(),CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return -1;
        std::array<uint8_t,8> route;
        DEVINST physical_node;
        if (!usb_node(node,vendor,product,physical_node,route)) return -1;
        routes.emplace(physical_node,route);
    }
    if (routes.empty()) return 0;
    if (routes.size()!=1) return -1;
    std::copy(routes.begin()->second.begin(),routes.begin()->second.end(),path);
    return 1;
#else
    return -1;
#endif
}
