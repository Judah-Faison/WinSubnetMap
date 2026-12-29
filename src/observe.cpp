#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <windivert.h>
#include <cstdio>
#include <cstring>

// No send API, no driver installation and no payload logging.
int main(int argc,char** argv) {
    if (argc!=3 || (strcmp(argv[1],"network") && strcmp(argv[1],"forward"))) {
        std::fprintf(stderr,"Usage: Observe.exe network|forward IPv4-filter\n");
        return 2;
    }
    auto dll=LoadLibraryExW(L"WinDivert.dll",nullptr,
        LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) { std::fprintf(stderr,"DLL load error %lu\n",GetLastError()); return 1; }
    decltype(&WinDivertOpen) openDriver{};
    decltype(&WinDivertRecv) receive{};
    auto p=GetProcAddress(dll,"WinDivertOpen");
    auto q=GetProcAddress(dll,"WinDivertRecv");
    if (!p || !q) { std::fprintf(stderr,"Missing WinDivert exports\n"); return 1; }
    std::memcpy(&openDriver,&p,sizeof p);
    std::memcpy(&receive,&q,sizeof q);
    bool forward=!strcmp(argv[1],"forward");
    HANDLE h=openDriver(argv[2],forward?WINDIVERT_LAYER_NETWORK_FORWARD:WINDIVERT_LAYER_NETWORK,
        0,WINDIVERT_FLAG_SNIFF|WINDIVERT_FLAG_RECV_ONLY|WINDIVERT_FLAG_NO_INSTALL);
    if (h==INVALID_HANDLE_VALUE) {
        std::fprintf(stderr,"WinDivertOpen error %lu (requires loaded driver and elevation)\n",GetLastError());
        return 1;
    }
    unsigned char packet[65535];
    WINDIVERT_ADDRESS a{};
    UINT len=0;
    std::puts("timestamp,layer,direction,ifIndex,src,dst,protocol,ipId,bytes");
    while (receive(h,packet,sizeof packet,&len,&a)) {
        if (len<20 || packet[0]>>4!=4) continue;
        std::printf("%lld,%s,%s,%u,%u.%u.%u.%u,%u.%u.%u.%u,%u,%u,%u\n",
            static_cast<long long>(a.Timestamp),argv[1],forward?"transit":(a.Outbound?"out":"in"),
            unsigned(a.Network.IfIdx),packet[12],packet[13],packet[14],packet[15],
            packet[16],packet[17],packet[18],packet[19],packet[9],
            (packet[4]<<8)|packet[5],len);
        std::fflush(stdout);
    }
    std::fprintf(stderr,"Receive error %lu\n",GetLastError());
    CloseHandle(h);
    return 1;
}
