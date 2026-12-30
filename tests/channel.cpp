#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <thread>
#include <iostream>
#include "../src/ipc.hpp"
static HANDLE stopEvent;
// Test on a dedicated pipe, never the installed service endpoint.
namespace ipc { constexpr wchar_t testEndpoint[]=LR"(\\.\pipe\WinSubnetMap.TestIPC)"; }
#define pipeName testEndpoint
#include "../src/channel.hpp"
#undef pipeName

int main(int argc,char** argv) {
    if(argc!=2) return 2;
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    ipc::Channel server;
    server.listen(argv[1]);
    for(int pass=0;pass<3;++pass) {
        assert(!server.poll());
        HANDLE client=CreateFileW(ipc::testEndpoint,FILE_READ_DATA|FILE_WRITE_DATA|SYNCHRONIZE,0,
            nullptr,OPEN_EXISTING,SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(client==INVALID_HANDLE_VALUE) { std::cerr<<GetLastError()<<std::endl; return 1; }
        for(int i=0;i<100 && !server.poll();++i) Sleep(5);
        assert(server.connected);
        std::thread worker([&]{
            ipc::Frame r{};
            DWORD n;
            assert(ReadFile(client,&r,sizeof r,&n,nullptr) && n==sizeof r);
            if(pass==1) ++r.seq;
            r.kind=ipc::accept;
            assert(WriteFile(client,&r,sizeof r,&n,nullptr));
        });
        bool rejected=false;
        try {
            ipc::Frame ping{}; ping.kind=ipc::heartbeat;
            assert(server.ask(ping).kind==ipc::accept);
        } catch(const std::runtime_error&) { rejected=true; }
        worker.join();
        assert(rejected==(pass==1));
        CloseHandle(client);
        try { server.ask({}); assert(false); } catch(const std::runtime_error&) {}
        server.reset();
    }
    std::cout<<"Local pipe reconnect, sequence validation and disconnect passed\n";
    CloseHandle(stopEvent);
}
