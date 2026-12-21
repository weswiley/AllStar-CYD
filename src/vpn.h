#pragma once
#include "site_config.h"
#include "lwip/sockets.h"
namespace vpn {
const char *host();
bool configure(const Site &next);
int qrSize();
uint32_t qrRevision();
bool qrDark(int x,int y);
void begin(Preferences &store);

void tick(bool connected);
bool enabled();
bool ready();
bool bindHub(struct ifreq &out);
const char *status();
}
