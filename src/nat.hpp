#pragma once
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>
#include <stdexcept>

namespace wsm {
using U = std::uint32_t;
using Port = std::uint16_t;
using Tick = std::uint64_t;
// All IPv4 values are in host byte order. Interface indexes are snapshot-local.
struct Prefix {
    U base, mask;
    bool contains(U ip) const { return (ip & mask) == base; }
    bool overlaps(Prefix p) const { return contains(p.base) || p.contains(base); }
};
struct Mapping {
    U index, local;
    Prefix physical, alias;
    bool allowLan;
    U physicalHost(U ip) const { return physical.base | (ip & ~alias.mask); }
    U virtualHost(U ip) const { return alias.base | (ip & ~physical.mask); }
};
inline void validate(const std::vector<Mapping>& maps) {
    for (const auto& a : maps) {
        if (!a.index || !a.alias.mask || a.alias.mask != a.physical.mask ||
            !a.physical.contains(a.local) || (a.alias.base & ~a.alias.mask))
            throw std::invalid_argument("Invalid interface or prefix");
        for (const auto& b : maps) {
            if (a.alias.overlaps(b.physical) || (&a != &b &&
                (a.index == b.index || a.alias.overlaps(b.alias))))
                throw std::invalid_argument("Ambiguous adapter or virtual prefix");
        }
    }
}

struct Packet {
    U src, dst;
    Port sport, dport;
    std::uint8_t protocol;
    Packet reverse() const { return {dst,src,dport,sport,protocol}; }
};
struct Key {
    U ingress;
    Packet p;
    auto fields() const { return std::tie(ingress,p.protocol,p.src,p.sport,p.dst,p.dport); }
    bool operator<(const Key& b) const { return fields() < b.fields(); }
};
struct Translation { U egress; Packet packet; };

// Single-owner table for one immutable mapping generation. Never transfer
// entries to a replacement snapshot, even if Windows reused an interface index.
class Flows {
    struct Entry { Translation result; Key peer; Tick expires; };
    std::map<Key,Entry> entries;
    const std::vector<Mapping> maps;
    const std::size_t limit;
    const Mapping* lan(U index) const {
        for (auto& m : maps) if (m.index == index) return &m;
        return nullptr;
    }
    void erasePair(std::map<Key,Entry>::iterator it) {
        entries.erase(it->second.peer);
        entries.erase(it);
    }
public:
    explicit Flows(const std::vector<Mapping>& snapshot, std::size_t capacity)
        : maps(snapshot), limit(capacity) { validate(maps); }
    bool lookup(Key k, Tick now, Translation& out) {
        auto it = entries.find(k);
        if (it == entries.end()) return false;
        if (it->second.expires <= now) { erasePair(it); return false; }
        out = it->second.result;
        return true;
    }
    void expire(Tick now) {
        for (auto it=entries.begin(); it!=entries.end(); )
            if (it->second.expires <= now) it=entries.erase(it);
            else ++it;
    }
    // Caller must authorize the client-side interface and destination,
    // supply a monotonic deadline and classify a new TCP/UDP flow.
    // Index zero denotes the local host. No port allocation or SNAT policy.
    bool begin(Key k, U egress, Tick now, Tick deadline, Translation& out) {
        if (deadline <= now || (k.p.protocol != 6 && k.p.protocol != 17)) return false;
        auto from=lan(k.ingress), to=lan(egress);
        if (!!from == !!to) return false; // never bridge two mapped LANs
        Packet wire=k.p;
        if (from) {
            if (!from->allowLan || !from->physical.contains(wire.src) ||
                wire.src == from->local) return false;
            for (auto& m : maps) if (m.alias.contains(wire.dst)) return false;
            wire.src=from->virtualHost(wire.src);
        } else {
            if (!to->alias.contains(wire.dst)) return false;
            wire.dst=to->physicalHost(wire.dst);
            if (wire.dst == to->local) return false;
        }
        Key back{egress,wire.reverse()};
        Translation unused{};
        if (lookup(k,now,unused) || lookup(back,now,unused)) return false;
        if (entries.size()/2 >= limit) expire(now);
        if (entries.size()/2 >= limit) return false;
        Translation forward{egress,wire};
        auto first=entries.emplace(k,Entry{forward,back,deadline});
        try {
            entries.emplace(back,Entry{{k.ingress,k.p.reverse()},k,deadline});
        } catch (...) { entries.erase(first.first); throw; }
        out=forward;
        return true;
    }
};
}
