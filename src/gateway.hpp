#pragma once
#include "policy.hpp"
#include "live.hpp"

namespace gateway {
constexpr wchar_t key[]=L"SOFTWARE\\WinSubnetMap";
constexpr wchar_t runtime[]=L"SOFTWARE\\WinSubnetMap\\Runtime";
using policy::check;
static std::string read(const wchar_t* path,const wchar_t* value) {
    wchar_t text[512]{};
    DWORD size=sizeof text;
    auto code=RegGetValueW(HKEY_LOCAL_MACHINE,path,value,RRF_RT_REG_SZ,nullptr,text,&size);
    if(code==ERROR_FILE_NOT_FOUND || code==ERROR_PATH_NOT_FOUND) return {};
    check(code,"Read gateway registry");
    std::wstring w(text);
    return {w.begin(),w.end()};
}
static void write(const wchar_t* path,const wchar_t* value,std::string data,bool temporary=false) {
    std::wstring w(data.begin(),data.end());
    HKEY h{};
    check(RegCreateKeyExW(HKEY_LOCAL_MACHINE,path,0,nullptr,temporary?REG_OPTION_VOLATILE:0,
        KEY_SET_VALUE,nullptr,&h,nullptr),"Open gateway registry (administrator required)");
    auto code=RegSetValueExW(h,value,0,REG_SZ,reinterpret_cast<const BYTE*>(w.c_str()),
        DWORD((w.size()+1)*sizeof(wchar_t)));
    RegCloseKey(h);
    check(code,"Write gateway registry");
}
static GUID adapter(const wchar_t* alias) {
    NET_LUID luid{};
    GUID id{};
    check(ConvertInterfaceAliasToLuid(alias,&luid),"Resolve adapter");
    check(ConvertInterfaceLuidToGuid(&luid,&id),"Resolve adapter GUID");
    return id;
}
static Prefix clientPrefix(std::string text) {
    if(text.find('/')==std::string::npos) text+="/32";
    if(text.find_first_not_of("0123456789./")!=std::string::npos)
        throw std::runtime_error("Expected client IPv4 or CIDR");
    std::istringstream line(identifier(GUID{})+" "+text+" off");
    auto p=parse(line).at(0).alias;
    if(!p.base || p.mask<0xff000000u || (p.base>>24)==127 || (p.base>>24)>=224)
        throw std::runtime_error("Expected unicast client network /8 to /32");
    return p;
}
static void configure(int argc,wchar_t** argv) {
    std::string spec;
    if(argc>2) {
        auto lan=adapter(argv[2]);
        auto rules=config();
        bool found=false;
        for(auto& r:rules) if(IsEqualGUID(r.id,lan)) found=true;
        if(!found) throw std::runtime_error("Map this LAN before enabling NAT");
        spec=identifier(lan);
        if(argc==5) {
            auto id=adapter(argv[3]);
            std::wstring text(argv[4]);
            auto clients=clientPrefix(std::string(text.begin(),text.end()));
            for(auto& r:rules) if(IsEqualGUID(id,r.id) || r.alias.overlaps(clients))
                throw std::runtime_error("Client overlaps mapped LAN or alias");
            spec+=" "+identifier(id)+" "+prefix(clients);
        }
    }
    write(key,L"Policy",spec);
    std::cout<<"Requested "<<(spec.empty()?"disabled":spec)<<". Check status for actual state.\n";
}
struct Plan {
    Mapping m{};
    U ingress=0;
    Prefix clients{};
    std::string spec;
    bool same(const Plan& b) const {
        return spec==b.spec && ingress==b.ingress && m.index==b.m.index &&
            m.local==b.m.local && m.alias.base==b.m.alias.base && m.alias.mask==b.m.alias.mask;
    }
};
static Plan resolve(const std::string& spec,const std::vector<Rule>& rules,const std::vector<Mapping>& maps) {
    Plan p;
    p.spec=spec;
    std::istringstream input(spec);
    std::string lan,client,range,extra;
    input>>lan;
    for(auto& m:maps) {
        NET_LUID luid{};
        GUID id{};
        check(ConvertInterfaceIndexToLuid(m.index,&luid),"Resolve index");
        check(ConvertInterfaceLuidToGuid(&luid,&id),"Resolve GUID");
        if(identifier(id)==lan) p.m=m;
    }
    if(!p.m.index) throw std::runtime_error("Waiting for selected LAN mapping");
    if(p.m.alias.mask>=0xfffffffeu || !p.m.alias.base || p.m.alias.base>>24==127 ||
        p.m.alias.base>>24>=224) throw std::runtime_error("Unsupported alias network");
    for(auto& m:maps) if(m.index!=p.m.index && m.physical.overlaps(p.m.physical))
        throw std::runtime_error("Overlapping LAN routes are ambiguous");
    if(input>>client) {
        if(!(input>>range) || input>>extra || client.size()!=38 || client.front()!='{')
            throw std::runtime_error("Invalid routed policy");
        p.clients=clientPrefix(range);
        GUID guid{};
        NET_LUID luid{};
        if(FAILED(CLSIDFromString(std::wstring(client.begin(),client.end()).c_str(),&guid)))
            throw std::runtime_error("Invalid client adapter");
        for(auto& r:rules) if(IsEqualGUID(guid,r.id) || r.alias.overlaps(p.clients))
            throw std::runtime_error("Client collides with a mapping");
        for(auto& m:maps) if(m.physical.overlaps(p.clients))
            throw std::runtime_error("Client overlaps physical LAN");
        check(ConvertInterfaceGuidToLuid(&guid,&luid),"Resolve client link");
        MIB_IF_ROW2 link{};
        link.InterfaceLuid=luid;
        check(GetIfEntry2(&link),"Read client interface");
        if(link.OperStatus!=IfOperStatusUp) throw std::runtime_error("Client link offline");
        MIB_IPINTERFACE_ROW row{};
        row.Family=AF_INET;
        row.InterfaceLuid=luid;
        check(GetIpInterfaceEntry(&row),"Read client forwarding");
        if(!row.ForwardingEnabled) throw std::runtime_error("Windows IPv4 forwarding is off on client interface");
        p.ingress=link.InterfaceIndex;
    }
    return p;
}
struct Active {
    Plan plan;
    policy::Guard guard;
    live::Session session;
    policy::Route route; // removed before the interception handles close
    explicit Active(Plan p,ipc::Channel* engine=nullptr):plan(p),session(p.m,p.clients) {
        policy::checkRoutes(p.m,nullptr);
        if(engine) {
            if(p.ingress) throw std::runtime_error("Developer channel is local only");
            ipc::Frame q{};
            q.kind=ipc::hello; q.index=p.m.index; q.base=p.m.alias.base; q.mask=p.m.alias.mask;
            q.physical=p.m.physical.base; q.local=p.m.local;
            if(engine->ask(q).kind!=ipc::accept) throw std::runtime_error("Engine rejected mapping");
            session.engine=engine;
        }
        guard.install(p.m.alias,p.ingress);
        session.clientIndex=p.ingress;
        auto range=[](const char* field,Prefix subnet) {
            return "("+std::string(field)+" >= "+ip(subnet.base)+" and "+field+" <= "+
                ip(subnet.base|~subnet.mask)+")";
        };
        auto dst=range("ip.DstAddr",p.m.alias);
        auto filter="ip and !impostor and ((outbound and "+dst+") or (inbound and ifIdx == "+
            std::to_string(p.m.index)+" and ip.DstAddr == "+ip(p.m.local)+" and "+
            range("ip.SrcAddr",p.m.physical)+" and (icmp or tcp or udp)))";
        session.network=WinDivertOpen(filter.c_str(),WINDIVERT_LAYER_NETWORK,0,0);
        if(session.network==INVALID_HANDLE_VALUE) check(GetLastError(),"WinDivert network");
        auto transit="ip and "+dst;
        session.forward=WinDivertOpen(transit.c_str(),WINDIVERT_LAYER_NETWORK_FORWARD,0,
            p.ingress?0:WINDIVERT_FLAG_DROP);
        if(session.forward==INVALID_HANDLE_VALUE) check(GetLastError(),"WinDivert forward");
        route.install(p.m);
        session.net=std::thread(&live::Session::pump,&session,session.network);
        if(p.ingress) session.fwd=std::thread(&live::Session::pump,&session,session.forward);
    }
    std::string report() {
        if(session.failed) throw std::runtime_error("Receive worker stopped");
        guard.verify();
        if(policy::nextHop(plan.m)!=ntohl(route.row.NextHop.Ipv4.sin_addr.s_addr))
            throw std::runtime_error("LAN gateway changed");
        route.verify();
        std::lock_guard<std::mutex> guardLock(session.lock);
        if(session.engine) {
            ipc::Frame q{};
            q.kind=ipc::heartbeat;
            if(session.engine->ask(q).kind!=ipc::accept) throw std::runtime_error("Engine unhealthy");
        }
        session.sweep(GetTickCount64());
        return "active "+prefix(plan.m.alias)+" -> "+prefix(plan.m.physical)+
            (plan.ingress?" clients="+prefix(plan.clients):" local only")+
            " flows="+std::to_string(session.slots.size())+" sent="+std::to_string(session.sent)+
            " replies="+std::to_string(session.replies)+" dropped="+std::to_string(session.drops)+
            " lastSendError="+std::to_string(session.lastError);
    }
};
}
