
#include <thread>
#include <mutex>
#include <windivert.h>

// A session has one immutable adapter and optionally one routed client.
// Tuple collisions fail closed. Ports are held with exclusive Winsock binds.
namespace live {
struct Slot {
    Packet original;
    Port wire;
    SOCKET socket;
    Tick until;
    U originalIndex;
    bool transit;
};
struct Session {
    Mapping m;
    U client;
    HANDLE network=INVALID_HANDLE_VALUE, forward=INVALID_HANDLE_VALUE;
    std::mutex lock;
    std::vector<Slot> slots;
    unsigned sent=0,replies=0,drops=0;
    Session(Mapping map,U remote):m(map),client(remote){}
    ~Session(){
        for(auto& s:slots) if(s.socket!=INVALID_SOCKET) closesocket(s.socket);
        for(auto h:{network,forward}) if(h!=INVALID_HANDLE_VALUE) WinDivertClose(h);
    }
    void sweep(Tick now) {
        for(auto i=slots.begin();i!=slots.end();) {
            if(i->until>now){ ++i; continue; }
            if(i->socket!=INVALID_SOCKET) closesocket(i->socket);
            i=slots.erase(i);
        }
    }
    bool route(U dst,U expected,bool direct) {
        SOCKADDR_INET target{},source{};
        target.Ipv4.sin_family=AF_INET;
        target.Ipv4.sin_addr.s_addr=htonl(dst);
        MIB_IPFORWARD_ROW2 row{};
        return !GetBestRoute2(nullptr,0,nullptr,&target,0,&row,&source) &&
            row.InterfaceIndex==expected && (!direct ||
            (!row.NextHop.Ipv4.sin_addr.s_addr && ntohl(source.Ipv4.sin_addr.s_addr)==m.local));
    }
    bool allocate(Packet p, U index,bool transit) {
        if(slots.size()>=2048) return false;
        SOCKET sock=INVALID_SOCKET;
        Port port=p.sport;
        if(p.protocol!=1) {
            sock=socket(AF_INET,p.protocol==6?SOCK_STREAM:SOCK_DGRAM,p.protocol);
            if(sock==INVALID_SOCKET) return false;
            BOOL yes=TRUE;
            sockaddr_in addr{};
            addr.sin_family=AF_INET;
            addr.sin_addr.s_addr=htonl(m.local);
            int size=sizeof addr;
            if(setsockopt(sock,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(char*)&yes,sizeof yes) ||
               bind(sock,(sockaddr*)&addr,size) || getsockname(sock,(sockaddr*)&addr,&size)) {
                closesocket(sock); return false;
            }
            port=addr.sin_port;
        } else {
            for(auto& s:slots) if(s.original.protocol==1 && s.wire==port && s.original.dst==p.dst)
                return false;
        }
        slots.push_back({p,port,sock,0,index,transit});
        return true;
    }
    bool process(HANDLE h,unsigned char* data,UINT n,WINDIVERT_ADDRESS a) {
        PWINDIVERT_IPHDR v=nullptr;
        PWINDIVERT_TCPHDR tcp=nullptr;
        PWINDIVERT_UDPHDR udp=nullptr;
        PWINDIVERT_ICMPHDR ic=nullptr;
        bool transit=h==forward;
        bool request=transit || a.Outbound;
        auto pass=[&]{return !request && WinDivertSend(network,data,n,nullptr,&a);};
        if(!WinDivertHelperParsePacket(data,n,&v,nullptr,nullptr,&ic,nullptr,&tcp,&udp,
            nullptr,nullptr,nullptr,nullptr) || !v || ntohs(v->Length)!=n ||
            (ntohs(v->FragOff0)&0x3fff) || (!tcp && !udp && !ic)) return pass();
        if(ic && (ic->Code || ic->Type!=(request?8:0))) return pass();
        Port id=0;
        if(ic) memcpy(&id,&ic->Body,2);
        Packet p{ntohl(v->SrcAddr),ntohl(v->DstAddr),tcp?tcp->SrcPort:udp?udp->SrcPort:id,
            Port(tcp?tcp->DstPort:udp?udp->DstPort:0),v->Protocol};
        Tick now=GetTickCount64();
        Slot* slot=nullptr;
        if(request) {
            U host=m.physicalHost(p.dst);
            if(!m.alias.contains(p.dst) || host==m.local || host==m.physical.base ||
               host==(m.physical.base|~m.physical.mask) || !route(host,m.index,true) ||
               (transit && (p.src!=client || a.Network.IfIdx!=m.index))) return false;
            for(auto& s:slots) {
                auto& o=s.original;
                if(s.transit==transit && o.src==p.src && o.dst==p.dst && o.protocol==p.protocol &&
                   o.sport==p.sport && o.dport==p.dport){slot=&s;break;}
            }
            if(!slot) {
                if(tcp && (!tcp->Syn || tcp->Ack || tcp->Rst || tcp->Fin)) return false;
                if(!allocate(p,a.Network.IfIdx,transit)) return false;
                slot=&slots.back();
            }
            v->SrcAddr=htonl(m.local); v->DstAddr=htonl(host);
            if(tcp) tcp->SrcPort=slot->wire;
            if(udp) udp->SrcPort=slot->wire;
        } else {
            if(a.Network.IfIdx!=m.index || p.dst!=m.local) return pass();
            for(auto& s:slots) {
                auto& o=s.original;
                if(o.protocol==p.protocol && m.physicalHost(o.dst)==p.src &&
                    s.wire==(ic?id:p.dport) && (ic || o.dport==p.sport)){slot=&s;break;}
            }
            if(!slot) return pass();
            v->SrcAddr=htonl(slot->original.dst); v->DstAddr=htonl(slot->original.src);
            if(tcp) tcp->DstPort=slot->original.sport;
            if(udp) udp->DstPort=slot->original.sport;
            if(slot->transit) {
                if(v->TTL<=1 || !route(client,clientIndex,false)) return false;
                --v->TTL;
                a.Outbound=1;
            } else a.Network.IfIdx=slot->originalIndex;
        }
        slot->until=now+(ic?10000:udp?60000:tcp->Rst?1000:tcp->Fin?30000:300000);
        if(!WinDivertHelperCalcChecksums(data,n,&a,0) || !WinDivertSend(h,data,n,nullptr,&a)) return false;
        if(request) ++sent; else ++replies;
        return true;
    }
    NET_IFINDEX clientIndex=0;
    void pump(HANDLE h) {
        unsigned char data[65535];
        UINT n;
        WINDIVERT_ADDRESS a{};
        while(WinDivertRecv(h,data,sizeof data,&n,&a)) {
            std::lock_guard<std::mutex> guard(lock);
            sweep(GetTickCount64());
            if(!process(h,data,n,a)) ++drops;
        }
        SetEvent(stopEvent);
    }
};
}
static int enable(int argc,wchar_t** argv) {
    NET_LUID luid{};
    if(ConvertInterfaceAliasToLuid(argv[2],&luid)) throw std::runtime_error("Unknown adapter");
    NET_IFINDEX index{};
    if(ConvertInterfaceLuidToIndex(&luid,&index)) return 1;
    auto rules=config();
    auto maps=snapshot(rules);
    Mapping selected{};
    for(auto& m:maps) if(m.index==index) selected=m;
    if(!selected.index || selected.alias.mask>=0xfffffffeu)
        throw std::runtime_error("No eligible active mapping");
    for(auto& m:maps) if(m.index!=index && m.physical.overlaps(selected.physical))
        throw std::runtime_error("Overlapping active links require further validation");
    IN_ADDR remote{};
    if(argc==5 && InetPtonW(AF_INET,argv[4],&remote)!=1) throw std::runtime_error("Invalid client IPv4");
    live::Session s(selected,ntohl(remote.s_addr));
    s.slots.reserve(2048);
    if(argc==5) {
        GUID guid{};
        if(!s.client || ConvertInterfaceAliasToLuid(argv[3],&luid) ||
           ConvertInterfaceLuidToGuid(&luid,&guid) || ConvertInterfaceLuidToIndex(&luid,&s.clientIndex) ||
           !s.route(s.client,s.clientIndex,false)) throw std::runtime_error("Client route mismatch");
        for(auto& r:rules) if(IsEqualGUID(guid,r.id) || r.alias.contains(s.client))
            throw std::runtime_error("Mapped LAN cannot be the client");
        for(auto& m:maps) if(m.physical.contains(s.client)) throw std::runtime_error("Client overlaps LAN");
    }
    auto range=[](const char* field,Prefix p) {
        return "("+std::string(field)+" >= "+ip(p.base)+" and "+field+" <= "+ip(p.base|~p.mask)+")";
    };
    auto dst=range("ip.DstAddr",selected.alias);
    auto filter="ip and !impostor and ((outbound and "+dst+") or (inbound and ifIdx == "+
        std::to_string(index)+" and ip.DstAddr == "+ip(selected.local)+" and "+
        range("ip.SrcAddr",selected.physical)+" and (icmp or tcp or udp)))";
    s.network=WinDivertOpen(filter.c_str(),WINDIVERT_LAYER_NETWORK,0,0);
    if(s.network==INVALID_HANDLE_VALUE) throw std::runtime_error("WinDivert network error "+std::to_string(GetLastError()));
    if(s.client) {
        auto transit="ip and !impostor and "+dst;
        s.forward=WinDivertOpen(transit.c_str(),WINDIVERT_LAYER_NETWORK_FORWARD,0,0);
        if(s.forward==INVALID_HANDLE_VALUE) throw std::runtime_error("WinDivert forward error "+std::to_string(GetLastError()));
    }
    HANDLE subs[3]{};
    if(NotifyUnicastIpAddressChange(AF_INET,onAddress,nullptr,FALSE,&subs[0]) ||
       NotifyIpInterfaceChange(AF_INET,onInterface,nullptr,FALSE,&subs[1]) ||
       NotifyRouteChange2(AF_INET,onRoute,nullptr,FALSE,&subs[2])) {
        for(auto h:subs) if(h) CancelMibChangeNotify2(h);
        throw std::runtime_error("Network watch failed");
    }
    std::thread net(&live::Session::pump,&s,s.network),fwd;
    if(s.client) fwd=std::thread(&live::Session::pump,&s,s.forward);
    std::cerr<<"Experimental NAT active. Ctrl+C stops. Network changes end this session.\n";
    HANDLE events[]={stopEvent,changed};
    while(WaitForMultipleObjects(2,events,FALSE,5000)==WAIT_TIMEOUT) {
        std::lock_guard<std::mutex> guard(s.lock);
        s.sweep(GetTickCount64());
        std::cerr<<"flows="<<s.slots.size()<<" requests="<<s.sent<<" replies="<<s.replies<<" drops="<<s.drops<<"\n";
    }
    for(auto h:subs) CancelMibChangeNotify2(h);
    WinDivertShutdown(s.network,WINDIVERT_SHUTDOWN_RECV);
    if(s.client) WinDivertShutdown(s.forward,WINDIVERT_SHUTDOWN_RECV);
    net.join();
    if(fwd.joinable()) fwd.join();
    return 0;
}

