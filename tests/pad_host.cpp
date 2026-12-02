/* Own topology fixtures; the actual Windows discovery can be run explicitly. */
#include "../src/native_pad_host.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc,char** argv) {
    if (argc==4 && !std::strcmp(argv[1],"probe")) {
        uint8_t path[8]; std::memset(path,0xA5,sizeof path);
        const int result=ps3_native_pad_usb_route(uint16_t(std::strtoul(argv[2],nullptr,16)),
            uint16_t(std::strtoul(argv[3],nullptr,16)),path);
        std::printf("Measured USB route result=%d",result);
        if(result==1) for (auto part:path) std::printf(" %u",part);
        std::puts("");return result==1 ? 0 : 1;
    }
    std::array<uint8_t,8> path;
    path.fill(0xA5);
    if (!usb_path(L"PCIROOT(0)#PCI(1400)#USBROOT(0)#USB(11)#USB(2)",path) ||
        path!=std::array<uint8_t,8>{11,2,0,0,0,0,0,0}) return 1;
    if (!usb_path(L"USBROOT(2)#USB(1)#USB(2)#USB(3)#USB(4)#USB(5)#USB(6)",path) ||
        path!=std::array<uint8_t,8>{1,2,3,4,5,6,0,0}) return 2;
    for (const auto* value:{L"USBROOT(0)",L"USBROOT(0)#USB(0)",L"USBROOT(0)#USB(-1)",L"USBROOT(0)#USB(256)",
         L"USBROOT(0)#USB(1)#USBMI(0)",L"USBROOT(0)#USB(1)x",L"USBROOT(0)#USB(1",L"USBROOT(0)#USB()",
         L"USBROOT(0)#USB(1)#USB(2)#USB(3)#USB(4)#USB(5)#USB(6)#USB(7)",L"INVALIDUSBROOT(0)#USB(1)",
         L"USBROOT()#USB(1)",L"USBROOT(x)#USB(1)",L"USBROOT(0x1)#USB(1)"}) {
        path.fill(0xA5);
        if (usb_path(value,path) || path!=std::array<uint8_t,8>{0xA5,0xA5,0xA5,0xA5,0xA5,0xA5,0xA5,0xA5}) return 3;
    }
    std::puts("USB route: measured port chain format, six-hop bound, terminators and rejected paths preserve outputs");
    return 0;
}
