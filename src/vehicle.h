#pragma once
#include <Arduino.h>
#include <Preferences.h>

namespace vehicle {
// No password is part of this record. All three fields are bearer credentials.
struct Session {
  char name[128], token[65], expiry[16];
  bool valid() const;
  bool expired() const;
  void wipe() { explicit_bzero(this,sizeof *this); }
};
void begin(Preferences &store);
bool enabled();
bool enable(bool on);
bool load(Session &s);
bool save(const Session &s);
bool forget();
bool saved();
}
