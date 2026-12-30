#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <iostream>
#include <string>
#include "engine.hpp"
using namespace ipc;

static int run(const wchar_t* adapter,const wchar_t* cidr) {
    NET_LUID luid{};
    NET_IFINDEX index{};
    if(ConvertInterfaceAliasToLuid(adapter,&luid) || ConvertInterfaceLuidToIndex(&luid,&index))
        throw std::runtime_error("Unknown adapter");
    auto pipe=CreateFileW(pipeName,FILE_READ_DATA|FILE_WRITE_DATA|SYNCHRONIZE,0,nullptr,
        OPEN_EXISTING,SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if(pipe==INVALID_HANDLE_VALUE)
        throw std::runtime_error("Host unavailable, busy or access denied: "+std::to_string(GetLastError()));
    Engine engine{};
    bool ready=false;
    Frame q{};
    DWORD n;
    while(ReadFile(pipe,&q,sizeof q,&n,nullptr) && n==sizeof q && q.signature==magic) {
        Frame r{};
        if(q.kind==hello) {
            if(q.index!=index || q.mask==0) throw std::runtime_error("Host authorizes another adapter");
            IN_ADDR addr{};
            addr.s_addr=htonl(q.base);
            wchar_t text[64]{};
            InetNtopW(AF_INET,&addr,text,64);
            auto expected=std::wstring(text)+L"/"+std::to_wstring(__builtin_popcount(q.mask));
            if(expected!=cidr) {
                std::wcerr<<L"Host permits "<<expected<<L" only.\n";
                return 2;
            }
            engine={};
            engine.local=q.local; engine.base=q.base; engine.mask=q.mask; engine.physical=q.physical;
            r.seq=q.seq; r.kind=ipc::accept;
            ready=true;
            std::wcout<<L"Authorized "<<adapter<<L" "<<expected<<L". Check status for activation. Ctrl+C disconnects."<<std::endl;
        } else if(ready) r=engine.decide(q,GetTickCount64());
        else break;
        if(!WriteFile(pipe,&r,sizeof r,&n,nullptr) || n!=sizeof r) break;
    }
    CloseHandle(pipe);
    std::cerr<<"Host disconnected. Check status.\n";
    return 1;
}
int wmain(int argc,wchar_t** argv) {
    std::wstring cmd=argc>1?argv[1]:L"";
    try {
        if(cmd==L"version") { std::cout<<"0.1.3\n"; return 0; }
        if(cmd==L"status" || cmd==L"stats") {
            wchar_t value[512]{};
            DWORD size=sizeof value;
            auto manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
            auto svc=manager?OpenServiceW(manager,L"WinSubnetMap",SERVICE_QUERY_STATUS):nullptr;
            SERVICE_STATUS state{};
            if(!svc || !QueryServiceStatus(svc,&state) || state.dwCurrentState!=SERVICE_RUNNING)
                throw std::runtime_error("Host is not running or unavailable");
            if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\WinSubnetMap\\Runtime",L"State",RRF_RT_REG_SZ,nullptr,value,&size))
                throw std::runtime_error("Host state unavailable");
            std::wcout<<value<<std::endl;
            return 0;
        }
        if(cmd==L"run" && argc==4) {
            WSADATA data{};
            if(WSAStartup(MAKEWORD(2,2),&data)) return 1;
            return run(argv[2],argv[3]);
        }
        std::cout<<"WinSubnetMap 0.1.3\n  run <adapter> <approved-network/prefix>\n  status | stats | version\n";
        return cmd==L"--help"?0:2;
    } catch(const std::exception& e) { std::cerr<<e.what()<<std::endl; return 1; }
}
