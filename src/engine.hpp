#pragma once
#include "ipc.hpp"
namespace ipc {
struct Flow {
    U src,dst,port,remotePort;
    Tick expires;
    bool established=false,closing=false;
};
struct Engine {
    std::map<std::pair<U,U>,Flow> flows;
    U local,base,mask,physical;
    void sweep(Tick now) {
        for(auto i=flows.begin();i!=flows.end();)
            if(i->second.expires<=now) i=flows.erase(i);
            else ++i;
    }
    Frame decide(Frame q,Tick now) {
        Frame r{};
        r.seq=q.seq;
        r.kind=reject;
        if(q.kind==heartbeat) { sweep(now); r.kind=ipc::accept; return r; }
        if(q.kind!=packet || (q.protocol!=1 && q.protocol!=6 && q.protocol!=17)) return r;
        bool outbound=q.flags&request;
        bool tcp=q.protocol==6;
        bool echo=q.protocol==1;
        auto key=std::make_pair(q.protocol,q.wire);
        if(q.flags&fresh) {
            if(!outbound || (q.dst&mask)!=base ||
               (tcp && (q.flags&(syn|ack|fin|rst))!=syn)) return r;
            if(flows.size()>=4096) sweep(now);
            if(flows.size()>=4096 && !flows.count(key)) return r;
            flows[key]={q.src,q.dst,q.sourcePort,q.destPort,now};
        }
        auto i=flows.find(key);
        if(i==flows.end()) return r;
        auto& f=i->second;
        if(!(q.flags&fresh) && f.expires<=now) return r;
        U host=physical|(f.dst&~mask);
        if(outbound) {
            if(q.src!=f.src || q.dst!=f.dst || q.sourcePort!=f.port || q.destPort!=f.remotePort) return r;
            r.src=local; r.dst=host; r.sourcePort=q.wire; r.destPort=f.remotePort;
        } else {
            if(q.src!=host || q.dst!=local || (echo?q.sourcePort!=q.wire:
                (q.sourcePort!=f.remotePort || q.destPort!=q.wire))) return r;
            r.src=f.dst; r.dst=f.src;
            r.sourcePort=echo?f.port:f.remotePort;
            r.destPort=echo?0:f.port;
        }
        if(tcp) {
            if(!outbound && (q.flags&syn) && (q.flags&ack)) f.established=true;
            if(q.flags&(fin|rst)) f.closing=true;
        }
        r.lifetime=echo?10000:!tcp?60000:q.flags&rst?1000:f.closing?30000:f.established?7200000:60000;
        f.expires=now+r.lifetime;
        r.kind=ipc::accept;
        return r;
    }
};
}
