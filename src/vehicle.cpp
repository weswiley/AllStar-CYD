#include "vehicle.h"
#include <SPIFFS.h>
#include <WiFi.h>
#include <mbedtls/gcm.h>
#include <esp_random.h>


namespace vehicle {
namespace {
Preferences *prefs=nullptr;
bool active=false, mounted=false;
constexpr char path[]="/community.hash";
constexpr char record[]="allscan.hash";
constexpr char keyName[]="asKey07";
constexpr unsigned char context[]="AllStar-CYD/Community/AllScan/v1";
struct Envelope {
  uint8_t iv[12], cipher[sizeof(Session)], tag[16];
};
static_assert(sizeof(Session)==209 && sizeof(Envelope)==237);
template<class Box,class Plain>
bool crypt(bool writing,Box &box,Plain &plain,const unsigned char *aad=context,size_t len=sizeof context) {
  static_assert(sizeof plain==sizeof box.cipher);
  uint8_t key[32]{};
  if (!prefs) return false;
  if (writing && !prefs->isKey(keyName)) {
    // Radio must be running for hardware entropy.
    if (WiFi.getMode()==WIFI_OFF) return false;
    esp_fill_random(key,sizeof key);
    if (prefs->putBytes(keyName,key,sizeof key)!=sizeof key) {
      explicit_bzero(key,sizeof key);
      return false;
    }
  } else if (!prefs->isKey(keyName) || prefs->getBytesLength(keyName)!=sizeof key ||
             prefs->getBytes(keyName,key,sizeof key)!=sizeof key) {
    explicit_bzero(key,sizeof key);
    return false;
  }
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  int rc=mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,key,256);
  explicit_bzero(key,sizeof key);
  auto data=reinterpret_cast<unsigned char*>(&plain);
  if (!rc && writing) {
    esp_fill_random(box.iv,sizeof box.iv);
    rc=mbedtls_gcm_crypt_and_tag(&g,MBEDTLS_GCM_ENCRYPT,sizeof plain,
       box.iv,sizeof box.iv,aad,len,data,box.cipher,sizeof box.tag,box.tag);
  } else if (!rc) {
    rc=mbedtls_gcm_auth_decrypt(&g,sizeof plain,box.iv,sizeof box.iv,
       aad,len,box.tag,sizeof box.tag,box.cipher,data);
  }
  mbedtls_gcm_free(&g);
  return rc==0;
}
}
bool Session::valid() const {
  if (!name[0] || name[127] || token[64] || expiry[15] ||
      strlen(token)!=64 || strspn(token,"0123456789abcdef")!=64 ||
      strlen(expiry)!=10 || strspn(expiry,"0123456789")!=10) return false;
  for (auto p=name;*p;++p) if (*p<33 || *p>126 || *p==';' || *p==',') return false;
  return true;
}
bool Session::expired() const { return !valid() || time(nullptr)>=atoll(expiry); }
bool enabled() { return active; }
bool enable(bool on) {
  if (!prefs || !prefs->putBool("vehicle",on)) return false;
  active=on;
  return true;
}
bool hasLogin(){ return prefs && prefs->isKey("asLogin"); }
bool seal(Login &login,LockedLogin &box,const Site &target) {
  return WiFi.getMode()!=WIFI_OFF &&
    crypt(true,box,login,reinterpret_cast<const unsigned char*>(&target),sizeof target);
}
bool unlock(Login &login,LockedLogin &box,const Site &target) {
  return crypt(false,box,login,reinterpret_cast<const unsigned char*>(&target),sizeof target)
    && login.user[0] && login.pass[0] && !login.user[32] && !login.pass[63];
}
bool readLogin(Login &login) {
  LockedLogin box{};
  return hasLogin() && prefs->getBytes("asLogin",&box,sizeof box)==sizeof box && unlock(login,box,site);
}
bool replace(Login &login) {
  LockedLogin box{};
  Login check{};
  return forget() && seal(login,box,site) &&
    prefs->putBytes("asLogin",&box,sizeof box)==sizeof box && readLogin(check) &&
    !strcmp(login.user,check.user) && !strcmp(login.pass,check.pass);
}
bool saved() {
  return prefs && (hasLogin() || prefs->isKey(record) || (mounted && SPIFFS.exists(path)));
}
bool load(Session &s) {
  s.wipe();
  Envelope box{};
  if (!prefs) return false;
  if (prefs->isKey(record)) {
    if (prefs->getBytesLength(record)!=sizeof box ||
        prefs->getBytes(record,&box,sizeof box)!=sizeof box) return false;
  } else {
    if (!mounted || !SPIFFS.exists(path)) return false;
    auto f=SPIFFS.open(path,FILE_READ);
    if (!f || f.size()!=sizeof box || f.read((uint8_t*)&box,sizeof box)!=sizeof box) return false;
  }
  if (crypt(false,box,s) && s.valid()) return true;
  s.wipe();
  return false;
}
bool save(const Session &s) {
  if (!prefs || WiFi.getMode()==WIFI_OFF || s.expired()) return false;
  Envelope box{};
  Session tmp=s;
  bool ok=crypt(true,box,tmp);
  tmp.wipe();
  if (!ok) return false;
  // Before committing, verify the round trip and rejection of a damaged tag.
  if (!crypt(false,box,tmp) || memcmp(&tmp,&s,sizeof tmp)) {
    tmp.wipe();
    return false;
  }
  tmp.wipe();
  box.tag[0]^=1;
  bool acceptedBadTag=crypt(false,box,tmp);
  tmp.wipe();
  box.tag[0]^=1;
  if (acceptedBadTag) return false;
  if (mounted && !prefs->isKey(record)) {
    auto f=SPIFFS.open(path,FILE_WRITE);
    if (!f || f.write((uint8_t*)&box,sizeof box)!=sizeof box) return false;
    f.close();
  } else if (prefs->putBytes(record,&box,sizeof box)!=sizeof box) return false;
  ok=load(tmp) && !memcmp(&tmp,&s,sizeof tmp);
  tmp.wipe();
  return ok;
}
bool forget() {
  if (!prefs) return false;
  bool ok=enable(false);
  if (hasLogin()) ok=prefs->remove("asLogin") && ok;
  if (prefs->isKey(keyName)) ok=prefs->remove(keyName) && ok;
  if (prefs->isKey(record)) ok=prefs->remove(record) && ok;
  if (mounted && SPIFFS.exists(path)) ok=SPIFFS.remove(path) && ok;
  return ok;
}
void begin(Preferences &store) {
  prefs=&store;
  // Never auto-format an unknown or unmounted partition.
  mounted=SPIFFS.begin(false);
  active=store.getBool("vehicle",false);
}
}
