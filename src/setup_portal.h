#pragma once
#include "site_config.h"
#include "vehicle.h"
#include "protected_nodes.h"
#include <Adafruit_ST7789.h>

struct Profile { char name[33], password[64]; };
namespace portal {
struct Trial {
  Profile wifi;
  Site site;
  hub::Protection keep;
  vehicle::LockedLogin login;
  uint8_t replaceLogin;
  uint8_t car, switching, brightness, flip180;
};
bool start(Preferences &store, Adafruit_ST7789 &display, bool saved, bool switching, uint8_t brightness,bool flipped);
bool tick();
void stop();
bool take(Preferences &store, Trial &out);
bool isTailnet(const char *host);
}
