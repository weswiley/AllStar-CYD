#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include "updates.h"

// Defer Arduino's default early acceptance until setup and the UI have run.
extern "C" bool verifyRollbackLater() { return true; }

namespace updates {
namespace {
constexpr char repo[]="https://github.com/weswiley/AllStar-CYD/releases/";
constexpr char cdn[]="https://release-assets.githubusercontent.com/";
constexpr char board[]="AllStar-CYD-NM-CYD-C5-16M";
constexpr int slotSize=0x640000;
std::atomic<State> phase{Idle};
std::atomic<int> percent{0}, retries{0};
char candidate[12]{}, digest[65]{};
int bytes=0;
const char *reason="";
constexpr int semver(const char *s) {
  int result=0;
  for (int i=0;i<3;++i) {
    if (*s<'0' || *s>'9' || (*s=='0' && s[1]>='0' && s[1]<='9')) return -1;
    int n=0;
    while (*s>='0' && *s<='9') {
      n=n*10+(*s++-'0');
      if (n>999) return -1;
    }
    result=result*1000+n;
    if (i<2 && *s++!='.') return -1;
  }
  return *s?-1:result;
}
static_assert(semver(current)>0 && semver("0.10.0")>semver("0.9.9"));
static_assert(semver("1.0.0-rc")<0 && semver("01.2.3")<0 && semver("1.2")<0);
constexpr bool newer(int candidateVersion,int installed) {
  return candidateVersion>installed && installed>=0;
}
static_assert(!newer(semver("0.20.0"),semver("0.21.0")));
static_assert(!newer(semver(current),semver(current)));
constexpr bool complete(bool ok,int received,int expected,bool matches) {
  return ok && received==expected && matches;
}
static_assert(!complete(true,4095,4096,true) && !complete(true,4096,4096,false));
static_assert(!complete(false,4096,4096,true) && complete(true,4096,4096,true));
bool layout(const esp_partition_t *part) {
  return part && part->size==slotSize &&
    ((part->subtype==ESP_PARTITION_SUBTYPE_APP_OTA_0 && part->address==0x10000) ||
     (part->subtype==ESP_PARTITION_SUBTYPE_APP_OTA_1 && part->address==0x650000));
}
constexpr bool exactRange(int start,int end,int total,int length,int offset,int expected) {
  return offset>0 && offset<expected && start==offset && end==expected-1 &&
         total==expected && length==expected-offset;
}
static_assert(exactRange(880,999,1000,120,880,1000));
static_assert(!exactRange(879,999,1000,120,880,1000));
static_assert(!exactRange(880,999,1001,120,880,1000));
static_assert(!exactRange(880,999,1000,119,880,1000));

struct Download {
  int first=-1,last=-1,total=-1;
  esp_http_client_handle_t client=nullptr;
  char location[2048]{};
  ~Download(){ close(); }
  void close(){ if (client) esp_http_client_cleanup(client); client=nullptr; }
  static esp_err_t header(esp_http_client_event_t *e) {
    if (e->event_id==HTTP_EVENT_ON_HEADER && e->header_key && e->header_value &&
        !strcasecmp(e->header_key,"Location")) {
      auto &dest=static_cast<Download*>(e->user_data)->location;
      if (strlen(e->header_value)<sizeof dest) strcpy(dest,e->header_value);
    }
    if (e->event_id==HTTP_EVENT_ON_HEADER && e->header_key && e->header_value &&
        !strcasecmp(e->header_key,"Content-Range")) {
      auto *d=static_cast<Download*>(e->user_data);
      int used=0;
      if (sscanf(e->header_value,"bytes %8d-%8d/%8d%n",&d->first,&d->last,&d->total,&used)!=3 ||
          e->header_value[used]) d->first=-1;
    }
    return ESP_OK;
  }
  int open(const char *url,int offset=0) {
    close();
    for (int hop=0;hop<4;++hop) {
      // Only GitHub release URLs. Never send AllScan cookies or follow HTTP.
      if (strncmp(url,repo,strlen(repo)) && strncmp(url,cdn,strlen(cdn))) return -1;
      esp_http_client_config_t cfg{};
      cfg.url=url;
      cfg.crt_bundle_attach=esp_crt_bundle_attach;
      cfg.disable_auto_redirect=true;
      cfg.timeout_ms=12000;
      cfg.buffer_size=4096;
      cfg.buffer_size_tx=3072;
      cfg.event_handler=header;
      cfg.user_data=this;
      cfg.user_agent="AllStar-CYD-OTA";
      client=esp_http_client_init(&cfg);
      location[0]=0;
      first=last=total=-1;
      if (!client) return -1;
      if (offset) {
        char range[32];
        snprintf(range,sizeof range,"bytes=%d-",offset);
        if (esp_http_client_set_header(client,"Range",range)!=ESP_OK) return -1;
      }
      if (esp_http_client_open(client,0)!=ESP_OK) return -1;
      auto length=esp_http_client_fetch_headers(client);
      int code=esp_http_client_get_status_code(client);
      if (code==200) return length>0 && length<=slotSize && (!offset || length==bytes)?int(length):-1;
      if (code==206 && length>0 && length<=slotSize &&
          exactRange(first,last,total,int(length),offset,bytes)) return int(length);
      if (code==404) return -2;
      if (!(code==301 || code==302 || code==303 || code==307 || code==308) || !location[0]) return -1;
      close();
      url=location;
    }
    return -1;
  }
};

State fail(const char *message){reason=message;return Failed;}
State check() {
  char url[128], text[160]{}, model[32]{};
  Download d;
  int size=-1;
  for (int i=0;i<3;++i) {
    if (i) { d.close(); delay(750*i); }
    snprintf(url,sizeof url,"%slatest/download/ota.txt?check=%08x",repo,unsigned(esp_random()));
    size=d.open(url);
    if (size==-2) return fail("No OTA release published");
    if (size<=0 || size>=int(sizeof text)) { size=-1; continue; }
    int used=0;
    while (used<size) {
      int n=esp_http_client_read(d.client,text+used,size-used);
      if (n<=0) break;
      used+=n;
    }
    if (used==size) { text[size]=0; break; }
    size=-1;
  }
  if (size<=0) return fail("Cannot read GitHub release");
  int end=0;
  if (sscanf(text,"%31s %11[0-9.] %7d %64[0-9a-f] %n",model,candidate,&bytes,digest,&end)!=4 ||
      end!=size || strcmp(model,board) || bytes<1024 || bytes>slotSize ||
      strlen(digest)!=64 || semver(candidate)<0) return fail("Invalid release info");
  return newer(semver(candidate),semver(current))?Available:Current;
}
State install() {
  const auto *running=esp_ota_get_running_partition();
  const auto *target=esp_ota_get_next_update_partition(nullptr);
  if (!layout(running) || !layout(target) || target->address==running->address ||
      bytes>int(target->size) || semver(candidate)<=semver(current)) return fail("Update layout mismatch");
  char url[160];
  snprintf(url,sizeof url,"%sdownload/v%s/AllStar-CYD-C5.bin",repo,candidate);
  Download d;
  uint8_t block[4096], hash[32];
  esp_ota_handle_t handle=0;
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  bool ok=mbedtls_sha256_starts(&sha,0)==0;
  const char *error="Download interrupted";
  int received=0;
  uint32_t started=millis();
  for (int attempt=0;ok && attempt<4 && received<bytes && millis()-started<360000;++attempt) {
    if (attempt) {
      d.close();
      retries=attempt;
      Serial0.printf("OTA retry %d offset=%d\n",attempt,received);
      delay(1000u<<(attempt-1));
    }
    int length=d.open(url,received);
    // A server ignoring Range may return the complete file. Discard its
    // prefix so neither the flash offset nor the running hash moves twice.
    if (length!=bytes && length!=bytes-received) continue;
    int skip=length==bytes?received:0;
    while (received<bytes && millis()-started<360000) {
      int want=min(4096,skip?skip:bytes-received);
      int n=esp_http_client_read(d.client,reinterpret_cast<char*>(block),want);
      if (n<=0) break;
      if (skip) { skip-=n; continue; }
      if (!received) {
        if (n<24) break;
        if (block[0]!=0xe9 || block[12]!=23 || block[13]!=0) {
          error="Wrong firmware image"; ok=false; break;
        }
        if (esp_ota_begin(target,bytes,&handle)!=ESP_OK) {
          error="Cannot start flash write"; ok=false; break;
        }
      }
      if (mbedtls_sha256_update(&sha,block,n)!=0 || esp_ota_write(handle,block,n)!=ESP_OK) {
        error="Flash or hash failure"; ok=false; break;
      }
      received+=n;
      percent=received*99/bytes;
    }
  }
  if (received==bytes) error="Checksum failed";
  ok=ok && received==bytes && mbedtls_sha256_finish(&sha,hash)==0;
  mbedtls_sha256_free(&sha);
  d.close();
  bool matches=false;
  if (ok) {
    char hex[65];
    for(int i=0;i<32;++i) snprintf(hex+2*i,3,"%02x",hash[i]);
    matches=!strcmp(hex,digest);
  }
  if (!complete(ok,received,bytes,matches)) {
    if (handle) esp_ota_abort(handle);
    return fail(error);
  }
  if (esp_ota_end(handle)!=ESP_OK || esp_ota_set_boot_partition(target)!=ESP_OK)
    return fail("Image validation failed");
  percent=100;
  return Restart;
}
void worker(void*) {
  State result=Failed;
  if (WiFi.status()!=WL_CONNECTED) result=fail("Connect Wi-Fi first");
  else {
    if (time(nullptr)<1735689600) {
      configTime(0,0,"time.cloudflare.com","pool.ntp.org");
      for(int i=0;i<100 && time(nullptr)<1735689600;++i) delay(100);
    }
    result=time(nullptr)<1735689600?fail("Clock sync failed"):phase==Installing?install():check();
  }
  phase=result;
  vTaskDelete(nullptr);
}
}
State state(){return phase.load();}
const char *detail(){return reason;}
const char *version(){return candidate;}
int progress(){return percent.load();}
int retry(){return retries.load();}
void start(bool write) {
  State previous=state();
  if (previous==Checking || previous==Installing || previous==Restart || (write && previous!=Available)) return;
  retries=0;
  percent=0;
  phase=write?Installing:Checking;
  if (xTaskCreate(worker,"github-ota",20480,nullptr,1,nullptr)!=pdPASS) phase=fail("Low memory");
}
void confirmBoot() {
  esp_ota_img_states_t s;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(),&s)==ESP_OK &&
      s==ESP_OTA_IMG_PENDING_VERIFY && esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK)
    Serial0.println("OTA boot confirmation failed");
}
}
