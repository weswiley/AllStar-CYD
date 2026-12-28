#pragma once
#include <stdint.h>
void cyd_hub_region(unsigned region,unsigned path);
unsigned cyd_requested_region(void);
unsigned cyd_advertised_region(void);
void cyd_relay_connected(unsigned region);
bool cyd_relay_tick(microlink_t *ml,uint64_t now);
void cyd_relay_announced(void);
