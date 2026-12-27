#include "relay_policy.h"
extern "C" uint16_t cyd_next_region(uint64_t now,bool up,uint16_t current,uint16_t peer,
                                    const uint16_t *regions,unsigned count) {
  static RelayPolicy policy;
  return policy.next(now,up,current,peer,regions,count);
}
