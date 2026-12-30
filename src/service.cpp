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
static std::filesystem::path configPath() {
    wchar_t path[32768];
    auto len=GetModuleFileNameW(nullptr,path,32768);
    if (!len || len>=32768) throw std::runtime_error("Cannot locate executable");
    return std::filesystem::path(path).replace_filename(L"WinSubnetMap.conf");
}
static std::vector<Rule> parse(std::istream& f) {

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
    if (f.bad()) throw std::runtime_error("Missing or unreadable mappings");
    return rules;
}
static std::vector<Rule> config() {
    auto path=configPath();
    if (!std::filesystem::exists(path)) return {};
    std::ifstream f(path);
    if (!f) throw std::runtime_error("Cannot read WinSubnetMap.conf");
    return parse(f);
}
static std::string identifier(GUID id) {
    wchar_t buf[40]{};
    StringFromGUID2(id,buf,40);
    std::wstring w(buf);
    return {w.begin(),w.end()};
}
static std::string prefix(Prefix p) {
    return ip(p.base)+"/"+std::to_string(__builtin_popcount(p.mask));
}
static void edit(const std::wstring& adapter, const std::wstring& range, bool remove) {
    GUID id{};
    NET_LUID luid{};
    if (adapter.size()==38 && adapter.front()=='{') {
        if (FAILED(CLSIDFromString(adapter.c_str(),&id))) throw std::runtime_error("Invalid GUID");
    } else if (ConvertInterfaceAliasToLuid(adapter.c_str(),&luid) ||
               ConvertInterfaceLuidToGuid(&luid,&id))
        throw std::runtime_error("Unknown interface. Use its Windows name or braced GUID.");
    auto path=configPath();
    auto tmp=path;
    tmp+=L".tmp";
    HANDLE file=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot create config temporary file. Run as administrator and check for a pending edit.");
    try {
        auto rules=config();
        bool found=false, allow=false;
        std::ostringstream output;
        for (const auto& r: rules) {
            if (IsEqualGUID(id,r.id)) { found=true; allow=r.allow; continue; }
            output<<identifier(r.id)<<" "<<prefix(r.alias)<<(r.allow?" on\n":" off\n");
        }
        if (remove && !found) throw std::runtime_error("No mapping for this adapter");
        if (!remove) {
            if (range.find_first_not_of(L"0123456789./")!=std::wstring::npos)
                throw std::runtime_error("Expected an IPv4 network in CIDR notation");
            output<<identifier(id)<<" "<<std::string(range.begin(),range.end())<<(allow?" on\n":" off\n");
        }
        auto data=output.str();
        std::istringstream check(data);
        parse(check);
        DWORD written=0;
        if (data.size()>MAXDWORD || !WriteFile(file,data.data(),DWORD(data.size()),&written,nullptr) ||
            written!=data.size() || !FlushFileBuffers(file)) throw std::runtime_error("Write failed");
        CloseHandle(file);
        file=INVALID_HANDLE_VALUE;
        if (!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot replace configuration. Retry when file is unlocked.");
    } catch (...) {
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        DeleteFileW(tmp.c_str());
        throw;
    }
    std::cout<<(remove?"Removed ":"Saved ")<<identifier(id)<<"\n";
}
static std::vector<Mapping> snapshot(const std::vector<Rule>& rules) {
    PMIB_UNICASTIPADDRESS_TABLE raw=nullptr;
    if (GetUnicastIpAddressTable(AF_INET,&raw)!=NO_ERROR)
        throw std::runtime_error("Cannot enumerate IPv4 addresses");
    std::unique_ptr<MIB_UNICASTIPADDRESS_TABLE,decltype(&FreeMibTable)> table(raw,FreeMibTable);
    std::vector<Mapping> result;
    if (rules.empty()) logLine("No mappings configured. Use map <adapter> <network/prefix>.");
    for (auto& rule:rules) {
        std::string label=identifier(rule.id)+" -> "+prefix(rule.alias);
        NET_LUID luid{};
        MIB_IF_ROW2 adapter{};
        if (ConvertInterfaceGuidToLuid(&rule.id,&luid)!=NO_ERROR) {
            logLine(label+" waiting: adapter absent"); continue;
        }
        adapter.InterfaceLuid=luid;
        if (GetIfEntry2(&adapter)!=NO_ERROR) { logLine(label+" waiting: adapter unavailable"); continue; }
        char alias[1024]{};
        if (WideCharToMultiByte(CP_UTF8,0,adapter.Alias,-1,alias,sizeof alias,nullptr,nullptr))
            label=std::string(alias)+" -> "+prefix(rule.alias);
        if (adapter.OperStatus!=IfOperStatusUp) { logLine(label+" waiting: offline"); continue; }
        std::string reason="no usable IPv4 address";
        bool found=false;
        for (ULONG i=0;i<raw->NumEntries;++i) {
            auto& a=raw->Table[i];
            if (a.InterfaceLuid.Value!=luid.Value || a.DadState!=IpDadStatePreferred ||
                a.SkipAsSource || a.OnLinkPrefixLength<1 || a.OnLinkPrefixLength>32) continue;
            U mask=0xffffffffu<<(32-a.OnLinkPrefixLength);
            U local=ntohl(a.Address.Ipv4.sin_addr.S_un.S_addr);
            if ((local>>16)==0xa9fe) { reason="link-local address"; continue; }
            if (mask<rule.alias.mask) { reason="physical "+prefix({local&mask,mask})+" is larger than the reservation"; continue; }
            if (found) {
                result.pop_back(); found=false; reason="multiple matching addresses"; break;
            }
            Prefix active{rule.alias.base | (local & mask & ~rule.alias.mask),mask};
            result.push_back({a.InterfaceIndex,local,{local&mask,mask},active,rule.allow});
            found=true;
        }
        logLine(label+(found?" matched "+prefix(result.back().alias):" waiting: "+reason));
    }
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
#include "gateway.hpp"
static DWORD monitor() {
    HANDLE subs[3]{};
    DWORD err=NO_ERROR;
    HANDLE watch=INVALID_HANDLE_VALUE;
    try {
        watch=FindFirstChangeNotificationW(configPath().parent_path().c_str(),FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (watch==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot watch configuration");
        if ((err=NotifyUnicastIpAddressChange(AF_INET,onAddress,nullptr,FALSE,&subs[0])) ||
            (err=NotifyIpInterfaceChange(AF_INET,onInterface,nullptr,FALSE,&subs[1])) ||
            (err=NotifyRouteChange2(AF_INET,onRoute,nullptr,FALSE,&subs[2])))
            throw std::runtime_error("Cannot subscribe to network changes");
        ipc::Channel channel;
        auto developer=consoleMode?std::string{}:gateway::read(gateway::key,L"Developer");
        auto lan=gateway::read(gateway::key,L"TestAdapter");
        auto range=gateway::read(gateway::key,L"TestPrefix");
        bool enabled=!developer.empty() && !lan.empty() && !range.empty();
        if(enabled) channel.listen(developer);
        status(SERVICE_RUNNING);
        HANDLE events[]={stopEvent,changed,watch};
        std::unique_ptr<gateway::Active> active;
        std::string last;
        Tick retry=0;
        for (;;) {
            DWORD w=WaitForMultipleObjects(3,events,FALSE,consoleMode?INFINITE:750);
            if (w==WAIT_OBJECT_0) break;
            if (w==WAIT_OBJECT_0+2) {
                if (!FindNextChangeNotification(watch)) { err=GetLastError(); break; }
            } else if (w!=WAIT_OBJECT_0+1 && w!=WAIT_TIMEOUT) { err=GetLastError(); break; }
            std::string report="disabled";
            try {
                auto spec=consoleMode?std::string{}:gateway::read(gateway::key,L"Policy");
                bool split=enabled && spec.empty();
                if(active && (active->session.engine!=nullptr)!=split) active.reset();
                if(!split) channel.reset();
                if(split) {
                    report="idle: awaiting local engine";
                    if(channel.poll()) spec=lan;
                }
                if(spec.empty()) active.reset();
                if(consoleMode || !spec.empty()) {
                    std::vector<Rule> rules;
                    if(split) {
                        std::istringstream row(lan+" "+range+" off");
                        rules=parse(row);
                        if(rules.size()!=1) throw std::runtime_error("Expected one approved mapping");
                        auto p=rules.front().alias;
                        if(p.mask<0xffff0000u || !((p.base>>24)==10 || (p.base>>16)==0xc0a8 ||
                            (p.base>>20)==0xac1)) throw std::runtime_error("Expected private /16 through /30");
                    } else rules=config();
                    auto maps=snapshot(rules);
                    if(consoleMode) continue;
                    auto plan=gateway::resolve(spec,rules,maps);
                    if(active && !active->plan.same(plan)) active.reset();
                    if(active) policy::checkRoutes(plan.m,&active->route);
                    if(!active) {
                        if(GetTickCount64()<retry) continue;
                        active=std::make_unique<gateway::Active>(plan,split?&channel:nullptr);
                    }
                    report=active->report();
                }
            } catch(const std::exception& e) {
                active.reset();
                channel.reset();
                retry=GetTickCount64()+750;
                report=std::string("waiting: ")+e.what();
                logLine(report);
            }
            if(!consoleMode && report!=last) {
                gateway::write(gateway::runtime,L"State",report,true);
                last=report;
            }
        }
    } catch (const std::exception& e) {
        logLine(e.what());
        if (!err) err=ERROR_INVALID_DATA;
    }
    if (watch!=INVALID_HANDLE_VALUE) FindCloseChangeNotification(watch);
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

// Local-only, transient gateway. No SCM registration, saved policy or config edits.
static int runLocal(const wchar_t* adapterName,const wchar_t* reservation) {
    auto id=gateway::adapter(adapterName);
    std::wstring range(reservation);
    if(range.find_first_not_of(L"0123456789./")!=std::wstring::npos)
        throw std::runtime_error("Expected IPv4 network/prefix");
    auto spec=identifier(id);
    std::istringstream row(spec+" "+std::string(range.begin(),range.end())+" off");
    auto rules=parse(row);
    auto plan=gateway::resolve(spec,rules,snapshot(rules));
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    changed=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!stopEvent || !changed || !SetConsoleCtrlHandler(interrupt,TRUE))
        throw std::runtime_error("Cannot initialize console controls");
    gateway::Active active(plan);
    std::cerr<<"Foreground only. Ctrl+C stops NAT and removes the temporary route.\n";
    HANDLE events[]={stopEvent,changed};
    for(;;) {
        std::cerr<<active.report()<<"\n";
        DWORD w=WaitForMultipleObjects(2,events,FALSE,2000);
        if(w==WAIT_OBJECT_0) return 0;
        if(w!=WAIT_TIMEOUT) throw std::runtime_error("Gateway worker stopped");
        auto current=gateway::resolve(spec,rules,snapshot(rules));
        if(!plan.same(current)) throw std::runtime_error("Link changed, stopping");
        policy::checkRoutes(plan.m,&active.route);
    }
}
static int command(int argc,wchar_t** argv) {
    const std::wstring cmd=argv[1];
    if (cmd==L"run" && argc==4) return runLocal(argv[2],argv[3]);
    if (cmd==L"version") { std::cout<<"0.1.4\n"; return 0; }
    if ((cmd==L"enable" && (argc==3 || argc==5)) || (cmd==L"disable" && argc==2)) {
        gateway::configure(argc,argv);
        return 0;
    }
    if (cmd==L"map" && argc==4) edit(argv[2],argv[3],false);
    else if (cmd==L"unmap" && argc==3) edit(argv[2],L"",true);
    else if ((cmd==L"status" || cmd==L"stats") && argc==2) {
        auto manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
        auto svc=manager?OpenServiceW(manager,name,SERVICE_QUERY_STATUS):nullptr;
        SERVICE_STATUS state{};
        bool known=svc && QueryServiceStatus(svc,&state);
        std::cerr<<"Service: "<<(!known?"unknown":state.dwCurrentState==SERVICE_RUNNING?"running":
            state.dwCurrentState==SERVICE_STOPPED?"stopped":"transitioning or paused")<<"\n";
        if (svc) CloseServiceHandle(svc);
        if (manager) CloseServiceHandle(manager);
        auto spec=gateway::read(gateway::key,L"Policy");
        std::cerr<<"Requested: "<<(spec.empty()?"disabled":spec)<<"\n";
        if(known && state.dwCurrentState==SERVICE_RUNNING)
            std::cerr<<"Gateway: "<<gateway::read(gateway::runtime,L"State")<<"\n";
        if(cmd==L"status") snapshot(config());
    } else {
        std::cout<<"WinSubnetMap 0.1.4\n  version\n  run <LAN> <network/prefix>      Foreground only (admin)\n  enable <LAN> [client-adapter client-IP-or-CIDR]  Persistent NAT (admin)\n  disable                        Disable persistent NAT (admin)\n  stats                          Show gateway counters\n"
            "  map <adapter> <network/prefix>  Save or replace one rule (admin)\n"
            "  unmap <adapter>                Remove one rule (admin)\n"
            "  status                         Show service state and current matches\n"
            "  --console                      Monitor until Ctrl+C\n";
        return cmd==L"--help" || cmd==L"help" ? 0 : 2;
    }
    return 0;
}
int wmain(int argc,wchar_t** argv) {
    consoleMode=argc>1;
    if (consoleMode && !(argc==2 && std::wstring(argv[1])==L"--console")) {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2,2),&data)) return 1;
        int result=1;
        try { result=command(argc,argv); }
        catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; }
        WSACleanup();
        return result;
    }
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
