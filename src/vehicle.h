#pragma once
#include <Arduino.h>
#include "site_config.h"
#include <Preferences.h>

namespace vehicle {
// No password is part of this record. All three fields are bearer credentials.
struct Session {
  char name[128], token[65], expiry[16];
  bool valid() const;
  bool expired() const;
  void wipe() { explicit_bzero(this,sizeof *this); }
};
struct Login {
  char user[33], pass[64];
  ~Login(){ explicit_bzero(this,sizeof *this); }
};
struct LockedLogin { uint8_t iv[12], cipher[sizeof(Login)], tag[16]; };
bool seal(Login &login,LockedLogin &box,const Site &target);
bool unlock(Login &login,LockedLogin &box,const Site &target);
bool replace(Login &login);
bool hasLogin();
bool readLogin(Login &login);
void begin(Preferences &store);
bool enabled();
bool enable(bool on);
bool load(Session &s);
bool save(const Session &s);
bool forget();
bool saved();
}
