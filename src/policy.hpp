#pragma once
#include <fwpmu.h>

// Values from the Windows SDK fwpmu.h (missing from MinGW's header).
namespace policy {
constexpr GUID inbound={0xc86fd1bf,0x21cd,0x497e,{0xa0,0xbb,0x17,0x42,0x5c,0x88,0x5c,0x58}};
constexpr GUID universal={0xeebecc03,0xced4,0x4380,{0x81,0x9a,0x27,0x34,0x39,0x7b,0x2b,0x74}};
constexpr GUID localAddress={0xd9ee00de,0xc1ef,0x4617,{0xbf,0xe3,0xff,0xd8,0xf5,0xa0,0x89,0x57}};
constexpr GUID arrival={0x667fd755,0xd695,0x434a,{0x8a,0xf5,0xd3,0x83,0x5a,0x12,0x59,0xbc}};

inline void check(DWORD code,const char* operation) {
    if(code) throw std::runtime_error(std::string(operation)+" failed: "+std::to_string(code));
}

// WinDivert's forward metadata only reports egress. Reject other arrivals
// before the packet reaches forwarding. This adds no permit rules.
struct Guard {
    HANDLE engine=nullptr;
    UINT64 id=0;
    void verify() {
        FWPM_FILTER0* f=nullptr;
        check(FwpmFilterGetById0(engine,id,&f),"Check WFP ingress restriction");
        FwpmFreeMemory0(reinterpret_cast<void**>(&f));
    }
    void install(Prefix alias,U clientIndex) {
        FWPM_SESSION0 session{};
        session.flags=0x1; // FWPM_SESSION_FLAG_DYNAMIC (Windows SDK fwpmtypes.h)
        check(FwpmEngineOpen0(nullptr,RPC_C_AUTHN_WINNT,nullptr,&session,&engine),"Open WFP");
        FWPM_FILTER_CONDITION0 terms[2]{};
        FWP_V4_ADDR_AND_MASK addr{alias.base,alias.mask};
        terms[0].fieldKey=localAddress;
        terms[0].matchType=FWP_MATCH_EQUAL;
        terms[0].conditionValue.type=FWP_V4_ADDR_MASK;
        terms[0].conditionValue.v4AddrMask=&addr;
        terms[1].fieldKey=arrival;
        terms[1].matchType=FWP_MATCH_NOT_EQUAL;
        terms[1].conditionValue.type=FWP_UINT32;
        terms[1].conditionValue.uint32=clientIndex;
        wchar_t title[]=L"WinSubnetMap: block unexpected alias ingress";
        FWPM_FILTER0 filter{};
        filter.displayData.name=title;
        filter.layerKey=inbound;
        filter.subLayerKey=universal;
        filter.action.type=FWP_ACTION_BLOCK;
        filter.numFilterConditions=clientIndex?2:1;
        filter.filterCondition=terms;
        check(FwpmFilterAdd0(engine,&filter,nullptr,&id),"Install WFP ingress restriction");
    }
    ~Guard(){ if(engine) FwpmEngineClose0(engine); }
};

// Windows needs a reachable next hop before outbound IP interception.
// Only use the selected LAN's own gateway. Never borrow another interface.
inline U nextHop(const Mapping& m) {
    PMIB_IPFORWARD_TABLE2 table=nullptr;
    check(GetIpForwardTable2(AF_INET,&table),"Enumerate gateways");
    std::unique_ptr<MIB_IPFORWARD_TABLE2,decltype(&FreeMibTable)> cleanup(table,FreeMibTable);
    U best=0, metric=UINT32_MAX;
    for(ULONG i=0;i<table->NumEntries;++i) {
        auto& r=table->Table[i];
        U hop=ntohl(r.NextHop.Ipv4.sin_addr.s_addr);
        if(r.InterfaceIndex!=m.index || r.DestinationPrefix.PrefixLength!=0 ||
           !r.ValidLifetime || !hop || hop==m.local || !m.physical.contains(hop)) continue;
        if(!best || r.Metric<metric) { best=hop; metric=r.Metric; }
    }
    if(!best) throw std::runtime_error("No on-link IPv4 gateway for selected LAN");
    return best;
}

struct Route {
    MIB_IPFORWARD_ROW2 row{};
    bool owned=false;
    Tick refresh=0;
    void install(const Mapping& m) {
        InitializeIpForwardEntry(&row);
        check(ConvertInterfaceIndexToLuid(m.index,&row.InterfaceLuid),"Resolve LAN");
        row.InterfaceIndex=m.index;
        row.DestinationPrefix.Prefix.Ipv4.sin_family=AF_INET;
        row.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr=htonl(m.alias.base);
        row.DestinationPrefix.PrefixLength=UCHAR(__builtin_popcount(m.alias.mask));
        row.NextHop.Ipv4.sin_family=AF_INET;
        row.NextHop.Ipv4.sin_addr.s_addr=htonl(nextHop(m));
        row.Protocol=static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);
        row.Metric=417;
        row.ValidLifetime=row.PreferredLifetime=90;
        row.Immortal=FALSE;
        check(CreateIpForwardEntry2(&row),"Create temporary alias route");
        owned=true;
        refresh=GetTickCount64()+30000;
    }
    bool ours() const {
        auto current=row;
        return owned && !GetIpForwardEntry2(&current) && current.Metric==row.Metric &&
            current.Protocol==row.Protocol && !current.Immortal && current.ValidLifetime<=90;
    }
    void verify() {
        if(!ours()) throw std::runtime_error("Alias route changed");
        if(GetTickCount64()>=refresh) {
            check(SetIpForwardEntry2(&row),"Renew alias route");
            refresh=GetTickCount64()+30000;
        }
    }
    ~Route(){ if(ours()) DeleteIpForwardEntry2(&row); }
};

// Reject competing exact or more-specific routes. Never adopt existing routes.
inline void checkRoutes(const Mapping& m,const Route* existing) {
    PMIB_IPFORWARD_TABLE2 table=nullptr;
    check(GetIpForwardTable2(AF_INET,&table),"Read routes");
    std::unique_ptr<MIB_IPFORWARD_TABLE2,decltype(&FreeMibTable)> freeTable(table,FreeMibTable);
    for(ULONG i=0;i<table->NumEntries;++i) {
        auto& r=table->Table[i];
        auto bits=r.DestinationPrefix.PrefixLength;
        if(!bits || bits>32) continue;
        Prefix p{ntohl(r.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr),0xffffffffu<<(32-bits)};
        // Windows adds a local /32 for the on-link broadcast after creation.
        // This address is never a valid NAT destination.
        if(p.mask==0xffffffffu && p.base==(m.alias.base|~m.alias.mask) &&
           r.InterfaceIndex==m.index && !r.NextHop.Ipv4.sin_addr.s_addr &&
           r.Protocol==MIB_IPPROTO_LOCAL) continue;
        if(existing && p.base==m.alias.base && p.mask==m.alias.mask &&
           r.InterfaceIndex==m.index && r.NextHop.Ipv4.sin_addr.s_addr==existing->row.NextHop.Ipv4.sin_addr.s_addr && r.Metric==417) continue;
        if(m.alias.overlaps(p) && (p.mask>=m.alias.mask || r.Protocol==MIB_IPPROTO_LOCAL))
            throw std::runtime_error("Alias route conflict: "+prefix(p));
        if(m.physical.overlaps(p) && r.InterfaceIndex!=m.index && r.Protocol==MIB_IPPROTO_LOCAL)
            throw std::runtime_error("Ambiguous physical link: "+prefix(p));
    }
}
}
