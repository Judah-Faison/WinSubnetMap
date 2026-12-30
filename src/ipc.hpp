#pragma once
#include "nat.hpp"
namespace ipc {
using namespace wsm;
constexpr wchar_t pipeName[]=LR"(\\.\pipe\WinSubnetMap.Local)";
constexpr U magic=0x57534d41;
enum Kind:U { hello=1, packet, heartbeat, accept, reject };
enum Flags:U { request=1, syn=2, ack=4, fin=8, rst=16, fresh=32 };
// Fixed-width metadata only. IPv4 in host order, ports in network order.
// No raw packets, file names, variable-length arguments or command strings.
struct Frame {
    U signature=magic,kind=0,seq=0,flags=0;
    U index=0,base=0,mask=0,physical=0,local=0;
    U src=0,dst=0,sourcePort=0,destPort=0,protocol=0,wire=0;
    U lifetime=0;
};
static_assert(sizeof(Frame)==64);
}
