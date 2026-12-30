#include "../src/engine.hpp"
#include <cassert>
#include <iostream>

int main() {
    using namespace ipc;
    for (U protocol : {1u,6u,17u}) {
        Engine engine{};
        engine.local=0xc0a8014c;
        engine.physical=0xc0a80100;
        engine.mask=0xffffff00;
        engine.base=0x0a0a0d00;
        Frame q{};
        q.kind=packet; q.seq=42; q.protocol=protocol;
        q.flags=request|fresh;
        q.src=engine.local; q.dst=engine.base+1;
        q.sourcePort=100; q.destPort=protocol==1?0:53; q.wire=500;
        if(protocol==6) {
            assert(engine.decide(q,1).kind==reject);
            q.flags|=syn;
        }
        auto r=engine.decide(q,2);
        assert(r.kind==accept && r.seq==42 && r.src==engine.local &&
               r.dst==engine.physical+1 && r.sourcePort==500 && r.destPort==q.destPort);
        Frame reply{};
        reply.kind=packet; reply.protocol=protocol; reply.wire=500;
        reply.src=engine.physical+2; reply.dst=engine.local;
        reply.sourcePort=protocol==1?500:q.destPort;
        reply.destPort=protocol==1?0:500;
        assert(engine.decide(reply,3).kind==reject);
        reply.src=r.dst;
        if(protocol==6) reply.flags=syn|ack;
        auto back=engine.decide(reply,4);
        assert(back.kind==accept && back.src==q.dst && back.dst==q.src);
        assert((protocol==1?back.sourcePort:back.destPort)==q.sourcePort);
        assert(engine.decide(reply,4+back.lifetime).kind==reject);
        q.dst=0x0a0a0e01;
        assert(engine.decide(q,5+back.lifetime).kind==reject);
        std::cout<<"Protocol "<<protocol<<": translation, reverse, mismatch, expiry passed\n";
    }
}
