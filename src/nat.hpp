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
}
