#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>
#include <memory>
#include "nat.hpp"

using namespace wsm;
static HANDLE stopEvent, changed;
static SERVICE_STATUS_HANDLE scm;
static wchar_t name[]=L"WinSubnetMap";
static bool consoleMode;
static void logLine(std::string s) {
    s += "\n";
    if (consoleMode) std::cerr << s;
    else OutputDebugStringA(s.c_str());
}
static std::string ip(U n) {
    IN_ADDR addr{};
    addr.S_un.S_addr=htonl(n);
    char buf[INET_ADDRSTRLEN]{};
    InetNtopA(AF_INET,&addr,buf,sizeof buf);
    return buf;
}
struct Rule { GUID id; Prefix alias; bool allow; };
static std::vector<Rule> config() {
    wchar_t path[32768];
    auto len=GetModuleFileNameW(nullptr,path,32768);
    if (!len || len>=32768) throw std::runtime_error("Cannot locate executable");
    std::ifstream f(std::filesystem::path(path).replace_filename(L"WinSubnetMap.conf"));
    if (!f) throw std::runtime_error("Cannot open WinSubnetMap.conf");
    std::vector<Rule> rules;
    std::string line;
    while (std::getline(f,line)) {
        line=line.substr(0,line.find('#'));
        std::istringstream row(line);
        std::string guid,cidr,mode,extra;
        if (!(row>>guid)) continue;
        Rule r{};
        if (!(row>>cidr>>mode) || row>>extra || guid.size()!=38 || guid[0]!='{' ||
            FAILED(CLSIDFromString(std::wstring(guid.begin(),guid.end()).c_str(),&r.id)) ||
            (mode!="off" && mode!="on")) throw std::runtime_error("Invalid mapping row");
        auto pos=cidr.find('/');
        IN_ADDR a{};
        if (pos==std::string::npos || InetPtonA(AF_INET,cidr.substr(0,pos).c_str(),&a)!=1)
            throw std::runtime_error("Invalid IPv4 prefix");
        auto bits=cidr.substr(pos+1);
        if (bits.empty() || bits.size()>2 || bits.find_first_not_of("0123456789")!=std::string::npos)
            throw std::runtime_error("Invalid prefix length");
        int n=std::stoi(bits);
        if (n<1 || n>32) throw std::runtime_error("Prefix must be /1 through /32");
        r.alias={ntohl(a.S_un.S_addr),0xffffffffu<<(32-n)};
        r.allow=mode=="on";
        if (r.alias.base & ~r.alias.mask) throw std::runtime_error("Expected network address");
        for (auto& old:rules)
            if (IsEqualGUID(r.id,old.id) || r.alias.overlaps(old.alias))
                throw std::runtime_error("Duplicate adapter or overlapping aliases");
        rules.push_back(r);
    }
    if (f.bad() || rules.empty()) throw std::runtime_error("Missing or unreadable mappings");
    return rules;
}
static std::vector<Mapping> snapshot(const std::vector<Rule>& rules) {
    PMIB_UNICASTIPADDRESS_TABLE raw=nullptr;
    if (GetUnicastIpAddressTable(AF_INET,&raw)!=NO_ERROR)
        throw std::runtime_error("Cannot enumerate IPv4 addresses");
    std::unique_ptr<MIB_UNICASTIPADDRESS_TABLE,decltype(&FreeMibTable)> table(raw,FreeMibTable);
    std::vector<Mapping> result;
    for (auto& rule:rules) {
        NET_LUID luid{};
        MIB_IF_ROW2 adapter{};
        if (ConvertInterfaceGuidToLuid(&rule.id,&luid)!=NO_ERROR) continue;
        adapter.InterfaceLuid=luid;
        if (GetIfEntry2(&adapter)!=NO_ERROR || adapter.OperStatus!=IfOperStatusUp) continue;
        bool found=false;
        for (ULONG i=0;i<raw->NumEntries;++i) {
            auto& a=raw->Table[i];
            if (a.InterfaceLuid.Value!=luid.Value || a.DadState!=IpDadStatePreferred ||
                a.SkipAsSource || a.OnLinkPrefixLength<1 || a.OnLinkPrefixLength>32) continue;
            U mask=0xffffffffu<<(32-a.OnLinkPrefixLength);
            if (mask!=rule.alias.mask) continue;
            if (found) throw std::runtime_error("Multiple matching addresses on one adapter");
            U local=ntohl(a.Address.Ipv4.sin_addr.S_un.S_addr);
            result.push_back({a.InterfaceIndex,local,{local&mask,mask},rule.alias,rule.allow});
            found=true;
        }
    }
    if (result.size()!=rules.size()) throw std::runtime_error("Waiting for all configured adapters and matching addresses");
    validate(result);
    return result;
}
static void WINAPI onAddress(void*,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE){SetEvent(changed);}
static void WINAPI onInterface(void*,PMIB_IPINTERFACE_ROW,MIB_NOTIFICATION_TYPE){SetEvent(changed);}
static void WINAPI onRoute(void*,PMIB_IPFORWARD_ROW2,MIB_NOTIFICATION_TYPE){SetEvent(changed);}
static DWORD WINAPI control(DWORD code,DWORD,void*,void*) {
    if (code==SERVICE_CONTROL_STOP || code==SERVICE_CONTROL_SHUTDOWN) SetEvent(stopEvent);
    else if (code!=SERVICE_CONTROL_INTERROGATE) return ERROR_CALL_NOT_IMPLEMENTED;
    return NO_ERROR;
}
static void status(DWORD state,DWORD err=0) {
    SERVICE_STATUS s{};
    s.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    s.dwCurrentState=state;
    s.dwWin32ExitCode=err;
    if (state==SERVICE_RUNNING) s.dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN;
    if (state==SERVICE_START_PENDING || state==SERVICE_STOP_PENDING) {
        s.dwWaitHint=10000; s.dwCheckPoint=1;
    }
    if (scm) SetServiceStatus(scm,&s);
}
static DWORD monitor() {
    HANDLE subs[3]{};
    DWORD err=NO_ERROR;
    try {
        const auto rules=config();
        if ((err=NotifyUnicastIpAddressChange(AF_INET,onAddress,nullptr,FALSE,&subs[0])) ||
            (err=NotifyIpInterfaceChange(AF_INET,onInterface,nullptr,FALSE,&subs[1])) ||
            (err=NotifyRouteChange2(AF_INET,onRoute,nullptr,FALSE,&subs[2])))
            throw std::runtime_error("Cannot subscribe to network changes");
        status(SERVICE_RUNNING);
        HANDLE events[]={stopEvent,changed};
        std::unique_ptr<Flows> flows;
        for (;;) {
            DWORD w=WaitForMultipleObjects(2,events,FALSE,INFINITE);
            if (w==WAIT_OBJECT_0) break;
            if (w!=WAIT_OBJECT_0+1) { err=GetLastError(); break; }
            flows.reset();
            try {
                auto maps=snapshot(rules);
                flows=std::make_unique<Flows>(maps,65536);
                for (auto& m:maps)
                    logLine("Monitor only: if="+std::to_string(m.index)+" local="+ip(m.local)+
                        " physical="+ip(m.physical.base)+" alias="+ip(m.alias.base)+
                        " LAN initiation="+(m.allowLan?"on":"off"));
            } catch (const std::runtime_error& e) { logLine(e.what()); }
              catch (const std::invalid_argument& e) { logLine(e.what()); }
        }
    } catch (const std::exception& e) {
        logLine(e.what());
        if (!err) err=ERROR_INVALID_DATA;
    }
    status(SERVICE_STOP_PENDING);
    for (auto h:subs) if (h) CancelMibChangeNotify2(h);
    return err;
}
static void WINAPI service(DWORD,wchar_t**) {
    scm=RegisterServiceCtrlHandlerExW(name,control,nullptr);
    if (!scm) return;
    status(SERVICE_START_PENDING);
    DWORD err=monitor();
    status(SERVICE_STOPPED,err);
}
static BOOL WINAPI interrupt(DWORD code) {
    if (code!=CTRL_C_EVENT && code!=CTRL_BREAK_EVENT) return FALSE;
    SetEvent(stopEvent); return TRUE;
}
int main(int argc,char** argv) {
    consoleMode=argc==2 && std::string(argv[1])=="--console";
    if (argc!=1 && !consoleMode) return ERROR_INVALID_PARAMETER;
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    changed=CreateEventW(nullptr,FALSE,TRUE,nullptr);
    if (!stopEvent || !changed) return ERROR_NOT_ENOUGH_MEMORY;
    WSADATA wsa{};
    int err=WSAStartup(MAKEWORD(2,2),&wsa);
    if (err) return err;
    if (consoleMode) {
        SetConsoleCtrlHandler(interrupt,TRUE);
        err=monitor();
        SetConsoleCtrlHandler(interrupt,FALSE);
    } else {
        SERVICE_TABLE_ENTRYW table[]={{name,service},{nullptr,nullptr}};
        if (!StartServiceCtrlDispatcherW(table)) err=GetLastError();
    }
    WSACleanup();
    return err;
}
