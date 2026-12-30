#include <thread>
#include <mutex>
#include <atomic>
#include "channel.hpp"
#include <windivert.h>
#undef __out
#undef __in

// A session has one immutable adapter and optionally a routed client prefix.
// Tuple collisions fail closed. Ports are held with exclusive Winsock binds.
namespace live {
struct Slot {
    Packet original;
    Port wire;
    SOCKET socket=INVALID_SOCKET;
    ~Slot(){ if(socket!=INVALID_SOCKET) closesocket(socket); }
    Tick until;
    U originalIndex;
    bool transit;
    bool established=false, closing=false;
};
struct Session {
    ipc::Channel* engine=nullptr;
    Mapping m;
    Prefix clients;
    HANDLE network=INVALID_HANDLE_VALUE, forward=INVALID_HANDLE_VALUE;
    std::mutex lock;
    // std::map keeps slot addresses stable until erase. Reserved ports
    // and echo IDs are unique per protocol in this session.
    std::map<Key,Slot> slots;
    using WireKey=std::pair<unsigned,Port>;
    std::map<WireKey,Slot*> reverse;
    Tick sent=0,replies=0,drops=0;
    DWORD lastError=0;
    Session(Mapping map,Prefix remote):m(map),clients(remote){}
    std::thread net,fwd;
    std::atomic<bool> failed{false}, stopping{false};
    ~Session(){
        stopping=true;
        for(auto h:{network,forward}) if(h!=INVALID_HANDLE_VALUE) WinDivertShutdown(h,WINDIVERT_SHUTDOWN_RECV);
        if(net.joinable()) net.join();
        if(fwd.joinable()) fwd.join();
        for(auto h:{network,forward}) if(h!=INVALID_HANDLE_VALUE) WinDivertClose(h);
    }
    Tick lastSweep=0;
    void sweep(Tick now) {
        if(now-lastSweep<500) return;
        lastSweep=now;
        for(auto i=slots.begin();i!=slots.end();) {
            auto& slot=i->second;
            if(slot.until>now){ ++i; continue; }
            reverse.erase({slot.original.protocol,slot.wire});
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
    Slot* allocate(Key key, U index,bool transit) {
        if(slots.size()>=4096) return nullptr;
        auto p=key.p;
        auto& entry=slots.try_emplace(key).first->second;
        entry.original=p;
        entry.originalIndex=index;
        entry.transit=transit;
        auto& sock=entry.socket;
        auto& port=entry.wire;
        if(p.protocol!=1) {
            sock=socket(AF_INET,p.protocol==6?SOCK_STREAM:SOCK_DGRAM,p.protocol);
            if(sock==INVALID_SOCKET) { slots.erase(key); return nullptr; }
            BOOL yes=TRUE;
            sockaddr_in addr{};
            addr.sin_family=AF_INET;
            addr.sin_addr.s_addr=htonl(m.local);
            int size=sizeof addr;
            if(setsockopt(sock,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(char*)&yes,sizeof yes) ||
               bind(sock,(sockaddr*)&addr,size) || getsockname(sock,(sockaddr*)&addr,&size)) {
                slots.erase(key); return nullptr;
            }
            port=addr.sin_port;
        } else {
            // Different clients may reuse the same ICMP identifier.
            for(;;) {
                port=htons(++nextId);
                if(!reverse.count({1,port})) break;
            }
        }
        if(!reverse.emplace(WireKey{p.protocol,port},&entry).second) {
            slots.erase(key); return nullptr;
        }
        return &entry;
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
        bool fresh=false;
        if(request) {
            U host=m.physicalHost(p.dst);
            if(!m.alias.contains(p.dst) || host==m.local || host==m.physical.base ||
               host==(m.physical.base|~m.physical.mask) || !route(host,m.index,true) ||
               (transit && (!clients.contains(p.src) || !route(p.src,clientIndex,false) || m.physical.contains(p.src) || a.Network.IfIdx!=m.index))) return false;
            Key key{transit?clientIndex:0,p};
            auto existing=slots.find(key);
            if(existing!=slots.end()) {
                auto& old=existing->second;
                if(old.until<=now || (tcp && tcp->Syn && !tcp->Ack && old.closing)) {
                    reverse.erase({old.original.protocol,old.wire});
                    slots.erase(existing);
                } else slot=&old;
            }
            if(!slot) {
                if(tcp && (!tcp->Syn || tcp->Ack || tcp->Rst || tcp->Fin)) return false;
                fresh=true;
                slot=allocate(key,a.Network.IfIdx,transit);
                if(!slot) return false;
            }

        } else {
            if(a.Network.IfIdx!=m.index || p.dst!=m.local) return pass();
            auto found=reverse.find({p.protocol,ic?id:p.dport});
            if(found==reverse.end()) return pass();
            slot=found->second;
            if(slot->until<=now || m.physicalHost(slot->original.dst)!=p.src ||
                (!ic && slot->original.dport!=p.sport)) return ic?pass():false;

            if(slot->transit) {
                if(v->TTL<=1 || !route(slot->original.src,clientIndex,false)) return false;
                --v->TTL;
                a.Outbound=1;
            } else a.Network.IfIdx=slot->originalIndex;
        }
        // Reservations are the authority for return destinations. The engine
        // never supplies packet data or a route, only a checked tuple and TTL.
        U src=request?m.local:slot->original.dst;
        U dst=request?m.physicalHost(p.dst):slot->original.src;
        Port sp=request?slot->wire:(ic?slot->original.sport:p.sport);
        Port dp=request?p.dport:(ic?0:slot->original.sport);
        if(engine) {
            ipc::Frame q{};
            q.kind=ipc::packet;
            if(request) q.flags|=ipc::request;
            if(fresh) q.flags|=ipc::fresh;
            if(tcp && tcp->Syn) q.flags|=ipc::syn;
            if(tcp && tcp->Ack) q.flags|=ipc::ack;
            if(tcp && tcp->Fin) q.flags|=ipc::fin;
            if(tcp && tcp->Rst) q.flags|=ipc::rst;
            q.src=p.src; q.dst=p.dst; q.sourcePort=p.sport; q.destPort=p.dport;
            q.protocol=p.protocol; q.wire=slot->wire;
            auto r=engine->ask(q);
            if(r.kind!=ipc::accept || r.src!=src || r.dst!=dst ||
               r.sourcePort!=sp || r.destPort!=dp || !r.lifetime ||
               r.lifetime>(tcp?7200000u:udp?300000u:30000u)) return false;
            slot->until=now+r.lifetime;
            slot->closing=tcp && (slot->closing || tcp->Fin || tcp->Rst);
            src=r.src; dst=r.dst; sp=Port(r.sourcePort); dp=Port(r.destPort);
        } else {
            if(tcp) {
                if(!request && tcp->Syn && tcp->Ack) slot->established=true;
                if(tcp->Fin || tcp->Rst) slot->closing=true;
            }
            slot->until=now+(ic?10000:udp?60000:tcp->Rst?1000:slot->closing?30000:
                slot->established?7200000:60000);
        }
        v->SrcAddr=htonl(src); v->DstAddr=htonl(dst);
        if(ic) memcpy(&ic->Body,&sp,2);
        if(tcp) { tcp->SrcPort=sp; tcp->DstPort=dp; }
        if(udp) { udp->SrcPort=sp; udp->DstPort=dp; }
        if(!WinDivertHelperCalcChecksums(data,n,&a,0)) return false;
        if(!WinDivertSend(h,data,n,nullptr,&a)) { lastError=GetLastError(); return false; }
        if(request) ++sent; else ++replies;
        return true;
    }
    Port nextId=Port(GetTickCount64());
    NET_IFINDEX clientIndex=0;
    void pump(HANDLE h) {
        unsigned char data[65535];
        UINT n;
        WINDIVERT_ADDRESS a{};
        while(!stopping && WinDivertRecv(h,data,sizeof data,&n,&a)) {
            std::lock_guard<std::mutex> guard(lock);
            if(stopping) break;
            try {
                sweep(GetTickCount64());
                if(!process(h,data,n,a)) ++drops;
            } catch(...) { break; }
        }
        if(!stopping) { failed=true; SetEvent(changed); }
    }
};
}
