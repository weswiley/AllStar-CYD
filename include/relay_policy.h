#pragma once
#include <stdint.h>

// One controller, one priority peer. Only the coordination task owns this policy.
struct RelayPolicy {
  uint64_t deadline=0;
  unsigned cursor=0;
  uint16_t triedPeer=0;
  constexpr uint16_t next(uint64_t now,bool up,uint16_t current,uint16_t peer,
                          const uint16_t *regions,unsigned count) {
    if (up) { deadline=0; triedPeer=0; cursor=0; return 0; }
    if (!deadline) { deadline=now+32000; return 0; }
    if (now<deadline) return 0;
    deadline=now+60000;
    if (peer && peer!=triedPeer) {
      triedPeer=peer;
      for (unsigned i=0;i<count;++i)
        if (regions[i]==peer && peer!=current) return peer;
    }
    for (unsigned i=0;i<count;++i) {
      cursor%=count;
      auto n=regions[cursor++];
      if (n && n!=current) return n;
    }
    return 0;
  }
};
constexpr bool testRelay() {
  RelayPolicy r;
  constexpr uint16_t map[]={16,7,9};
  return !r.next(1,false,16,9,map,3) && !r.next(32000,false,16,9,map,3)
    && r.next(32001,false,16,9,map,3)==9 && !r.next(40000,false,9,9,map,3)
    && r.next(92001,false,9,9,map,3)==16 && r.next(152001,false,16,9,map,3)==7
    && !r.next(212001,true,7,9,map,3) && !r.next(300000,false,7,9,map,3)
    && !r.next(332000,false,16,9,map,1) && !r.next(392000,false,16,7,map,0);
}
static_assert(testRelay());
