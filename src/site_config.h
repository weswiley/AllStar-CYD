#pragma once
#include <Preferences.h>
struct Site {
  char node[8], host[96], device[33], tlsName[96], certificate[2304];
  bool tailscale;
};
inline Site site{};
inline bool configured(){ return site.node[0] && site.host[0]; }
