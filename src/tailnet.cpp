#include <Arduino.h>
#include <atomic>
#include "vpn.h"
#include "vehicle.h"
#include "microlink.h"
#include "lwip/tcpip.h"
#include "lwip/netif.h"
#include "qrcodegen.h"
#include "esp_rom_crc.h"
extern "C" unsigned cyd_requested_region(void);
extern "C" unsigned cyd_advertised_region(void);
extern "C" bool cyd_peer_ready(microlink_t *,uint32_t,bool,int *);

namespace vpn {
namespace {
Preferences *prefs;

microlink_t *client;
bool wanted=true, started=false;
std::atomic<bool> available{false};
const char *message="Waiting for Wi-Fi";
uint32_t nextAttempt;
constexpr int qrBytes=qrcodegen_BUFFER_LEN_FOR_VERSION(12);
uint8_t matrix[qrBytes];
uint32_t revision=0;
void show(const char *s) {
  if (strcmp(message,s)) { message=s; Serial0.printf("Tailnet %s\n",s); }
}
bool route(ifreq &out) {
  uint32_t ip=microlink_get_vpn_ip(client);
  if (!ip) return false;
  bool found=false;
  LOCK_TCPIP_CORE();
  for (netif *n=netif_list;n;n=n->next) {
    if (n->name[0]!='w' || n->name[1]!='g' || !netif_is_up(n) ||
        !netif_is_link_up(n) || netif_ip4_addr(n)->addr!=htonl(ip)) continue;
    auto index=netif_get_index(n);
    found=netif_get_by_index(index)==n && netif_index_to_name(index,out.ifr_name);
    break;
  }
  UNLOCK_TCPIP_CORE();
  return found;
}
bool makeCode() {
  char url[MICROLINK_AUTH_URL_MAX]={};
  static uint8_t scratch[qrBytes];
  constexpr char prefix[]="https://login.tailscale.com/";
  bool ok=microlink_get_auth_url(client,url,sizeof url)==ESP_OK &&
      !strncmp(url,prefix,sizeof(prefix)-1) && url[sizeof(prefix)-1];
  if (ok) {
    // Redraw only on a changed follow-up URL. CRC is a display cache tag.
    uint32_t tag=esp_rom_crc32_le(0,reinterpret_cast<const uint8_t*>(url),strlen(url));
    if (!matrix[0] || tag!=revision) {
      ok=qrcodegen_encodeText(url,scratch,matrix,qrcodegen_Ecc_MEDIUM,1,12,qrcodegen_Mask_AUTO,true);
      revision=tag;
    }
  }
  explicit_bzero(url,sizeof url);
  explicit_bzero(scratch,sizeof scratch);
  return ok;
}
}
void begin(Preferences &store) {
  prefs=&store;
  if (store.getBytesLength("site")==sizeof site)
    store.getBytes("site",&site,sizeof site);
  wanted=site.tailscale;
  if (!wanted) show("Off - direct HTTPS");
}
const char *host(){ return site.host; }
bool configure(const Site &next) {
  if (!prefs || started) return false;
  // Never carry login cookies across changes to a service or trust anchor.
  if (memcmp(&site,&next,sizeof site) && vehicle::saved() && !vehicle::forget()) return false;
  if (prefs->putBytes("site",&next,sizeof next)!=sizeof next) return false;
  site=next;
  wanted=site.tailscale;
  show(wanted?"Waiting for Wi-Fi":"Off - direct HTTPS");
  return true;
}
bool enabled(){return wanted;}
bool ready(){return configured() && (!wanted || available.load());}
bool bindHub(ifreq &out){return available.load() && route(out);}
const char *status(){return message;}
int qrSize(){return matrix[0];}
uint32_t qrRevision(){return revision;}
bool qrDark(int x,int y){return qrcodegen_getModule(matrix,x,y);}
void tick(bool connected) {
  if (!wanted) return;
  if (!prefs) return show("Storage unavailable");
  auto state=started?microlink_get_state(client):ML_STATE_IDLE;
  if (!connected || state!=ML_STATE_CONNECTED) available=false;
  if (matrix[0] && (!connected || state!=ML_STATE_NEEDS_LOGIN))
    explicit_bzero(matrix,sizeof matrix);
  if (!connected) return show("Waiting for Wi-Fi");
  uint32_t now=millis();
  if (!started) {
    if (nextAttempt && int32_t(now-nextAttempt)<0) return;
    if (time(nullptr)<1735689600) {
      static uint32_t lastSync=0;
      if (!lastSync || now-lastSync>=15000) {
        configTime(0,0,"time.cloudflare.com","pool.ntp.org");
        lastSync=now;
      }
      return show("Syncing clock");
    }
    nextAttempt=now+15000;
    if (!client) {
      microlink_config_t cfg{};
      cfg.device_name=site.device;
      cfg.enable_derp=cfg.enable_stun=cfg.enable_disco=true;
      cfg.max_peers=8;
      cfg.disco_heartbeat_ms=2000;
      cfg.priority_peer_ip=microlink_parse_ip(site.host);
      client=microlink_init(&cfg);
    }
    if (!client || microlink_start(client)!=ESP_OK) return show("Start failed - retry");
    started=true;
    return show("Connecting");
  }
  switch (state) {
    case ML_STATE_NEEDS_LOGIN:
      if (!makeCode()) { explicit_bzero(matrix,sizeof matrix); return show("Waiting for login URL"); }
      return show("Scan QR to authorize");
    case ML_STATE_AUTH_FAILED: return show("Check device approval");
    case ML_STATE_ERROR: return show("Connection error");
    case ML_STATE_CONNECTED: break;
    default: return show("Connecting");
  }
  static unsigned previous=0, relay=0;
  static uint32_t lastRequest=0;
  static uint32_t switched=0;
  unsigned requested=cyd_requested_region(), current=cyd_advertised_region();
  if (requested!=previous) {
    previous=requested;
    switched=now;
    Serial0.printf("Tailnet requesting relay %u\n",requested);
  }
  if (current!=relay) {
    relay=current;
    lastRequest=0; // Ask promptly on the newly connected relay.
    Serial0.printf("Tailnet preferred relay %u\n",current);
  }
  // A first handshake can itself bring the netif link up.
  bool request=!lastRequest || now-lastRequest>=8000;
  int queued=0;
  if (!cyd_peer_ready(client,microlink_parse_ip(site.host),request,&queued)) {
    if (request) {
      lastRequest=now;
      Serial0.printf("Tailnet handshake queue rc=%d\n",queued);
    }
    available=false;
    return show(requested && now-switched<12000?"Switching relay":"Waiting for hub peer");
  }
  ifreq iface{};
  available=route(iface);
  show(available?"Tailnet ready":"Waiting for route");
}
}
