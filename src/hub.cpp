#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include "esp_http_client.h"
#include "esp_sntp.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "hub.h"
#include "vehicle.h"
#include "vpn.h"
#include "tls_memory.h"
#include "trust.h"

extern "C" unsigned cyd_peer_path(void);
extern "C" unsigned cyd_peer_region(void);
extern "C" unsigned cyd_connected_region(void);
namespace hub {
namespace {
const char *const id=site.node;
std::atomic<bool> running{false};
Snapshot snapshot{}, published{};
Plan pending{};
uint32_t commandStart=0;
std::atomic<bool> acceptedByHub{false};
// Only the UI owns these fields. The prefetch task hands the HTTP channel
// back via ready. It has no command body and never touches published links.
bool preparing=false, abandoned=false, submitted=false;
Plan requested{};
std::atomic<bool> ready{false};
int preparedCode=0;
uint32_t preparedAt=0;
bool consumePrepared=false;
constexpr bool freshPermission(int code,uint32_t age) {
  return code==200 && age<=2000;
}
static_assert(freshPermission(200,2000) && !freshPermission(200,2001));
static_assert(!freshPermission(403,0) && !freshPermission(-1,0));
enum class Step { Wait, Discard, Execute };
constexpr Step handoff(bool cancelled,bool confirmed,bool fresh,bool authorized) {
  if (cancelled || !authorized) return Step::Discard;
  if (confirmed) return Step::Execute;
  return fresh?Step::Wait:Step::Discard;
}
static_assert(handoff(true,true,true,true)==Step::Discard);
static_assert(handoff(false,false,true,true)==Step::Wait);
static_assert(handoff(false,false,false,true)==Step::Discard);
static_assert(handoff(false,true,true,false)==Step::Discard);
static_assert(handoff(false,true,false,true)==Step::Execute); // fresh GET
static_assert(handoff(false,true,true,true)==Step::Execute);
unsigned expected;
unsigned requiredSpokes;
char form[384]{};
vehicle::Session session{};
bool savePending=false;
bool restorePending=false, checkAccess=false, rejected=false;
uint32_t checkedAt;
Catalog catalog{};
bool syncRequested, manualLinked;
struct Request {
  struct ifreq iface{};
  char bound[IFNAMSIZ]{};
  vehicle::Session issued{};
  bool stream=false, closeRequested=false, reusable=false;
  bool reused=false;
  const char *stage=nullptr;
  uint32_t start=0, opened=0, headers=0, drainedAt=0;
  uint32_t station=0;
  bool tunneled=false;
  void finish() {
    if (stage && (pending.action!=Action::None || millis()-start>=1200 || failure)) {
      const uint32_t total=millis()-start;
      const uint32_t h=headers?headers:total;
      const uint32_t o=opened?opened:h;
      if (vpn::enabled()) {
        unsigned path=cyd_peer_path();
        Serial0.printf("Tailnet peerHint=%s relay=%u peerRelay=%u rssi=%d\n",
          path==2?"direct":path==1?"relay":"unknown",cyd_connected_region(),
          cyd_peer_region(),int(WiFi.RSSI()));
      }
      Serial0.printf("Hub timing %s %s open=%lu headers=%lu body=%lu ms\n",
          stage,reused?"reuse":"new",(unsigned long)o,(unsigned long)(h-o),(unsigned long)(total-h));
    }
    stage=nullptr;
    start=opened=headers=0;
  }
  const char *failure=nullptr;
  int fail(const char *stage,const char *cause,int code) {
    int tls=0, flags=0, socketError=0;
    if (client) {
      socketError=esp_http_client_get_errno(client);
      esp_http_client_get_and_clear_last_tls_error(client,&tls,&flags);
    }
    Serial0.printf("Hub %s %s rc=%d socket=%d tls=%d verify=%x heap=%u\n",
      stage,cause,code,socketError,tls,unsigned(flags),unsigned(ESP.getMaxAllocHeap()));
    failure=flags?"Certificate check failed":cause;
    return -1;
  }
  esp_http_client_handle_t client=nullptr;
  char cookie[480]{};
  ~Request() { reset(); }
  void reset() {
    finish();
    if (client) esp_http_client_cleanup(client);
    client=nullptr;
    reusable=false;
    failure=nullptr;
    closeRequested=stream=false;
    explicit_bzero(cookie,sizeof cookie);
    issued.wipe();
  }
};

template<size_t N>
void copyCookie(char (&out)[N], const char *value) {
  size_t n=strcspn(value,";");
  if (!n || n>=N || !strncmp(value,"deleted",7)) return;
  for (size_t i=0;i<n;++i) if (value[i]<33 || value[i]>126) return;
  memcpy(out,value,n);
  out[n]=0;
}
esp_err_t header(esp_http_client_event_t *e) {
  if (e->event_id!=HTTP_EVENT_ON_HEADER || !e->header_key || !e->header_value) return ESP_OK;
  Request &req=*static_cast<Request*>(e->user_data);
  auto v=e->header_value;
  if (!strcasecmp(e->header_key,"Connection") && !strcasecmp(v,"close"))
    req.closeRequested=true;
  if (!strcasecmp(e->header_key,"Content-Type"))
    req.stream=!strncasecmp(v,"text/event-stream",17);
  if (!strcasecmp(e->header_key,"Set-Cookie")) {
    if (!strncmp(v,"name=",5)) copyCookie(req.issued.name,v+5);
    if (!strncmp(v,"cpass=",6)) copyCookie(req.issued.token,v+6);
    if (!strncmp(v,"lexp=",5)) copyCookie(req.issued.expiry,v+5);
  }
  return ESP_OK;
}

// A single worker owns both handles. Only finite, drained responses may
// persist between actions. A dashboard feed is never a control preflight.
Request channel, live;
char remainder[256];
int remaining=0;
bool dashboardFeed=false;
uint32_t feedAt=0;
void closeLive() {
  live.reset();
  remaining=0;
  dashboardFeed=false;
}
constexpr bool withinLease(bool drained,uint32_t age,bool sameRoute) {
  return drained && age<3000 && sameRoute;
}
static_assert(withinLease(true,2999,true) && !withinLease(true,3000,true));
static_assert(!withinLease(true,0,false) && !withinLease(false,1,true));
constexpr bool canReuse(bool complete,bool closeRequested,int bytes,int64_t declared,bool chunked,bool drained) {
  return complete && !closeRequested && bytes>0 && (chunked?drained:declared==bytes);
}
static_assert(canReuse(true,false,4093,4093,false,false));
static_assert(canReuse(true,false,52,-1,true,true));
static_assert(!canReuse(true,true,52,52,false,true));
static_assert(!canReuse(false,false,52,52,false,true));
static_assert(!canReuse(true,false,52,100,false,true));
static_assert(!canReuse(true,false,52,-1,true,false));
void finishFinite(Request &r,int bytes,bool drained) {
  r.finish();
  r.drainedAt=millis();
  r.reusable=canReuse(esp_http_client_is_complete_data_received(r.client),r.closeRequested,
    bytes,esp_http_client_get_content_length(r.client),esp_http_client_is_chunked_response(r.client),drained);
}

// A reused socket can retry only a GET. Never retry a POST after open.
int openRequest(Request &r,bool login,const char *command=nullptr,bool permissions=false) {
  const char *stage=login?"Login":permissions?"Permission":command?"Command":"Status";
  if (!configured() || !vpn::ready()) return r.fail(stage,"VPN unavailable",-1);
  char url[192],statusPath[64];
  snprintf(statusPath,sizeof statusPath,"astapi/server.php?nodes=%s",id);
  snprintf(url,sizeof url,"https://%s/allscan/%s",vpn::host(),
           permissions?"simple/":login?"user/":command?"astapi/connect.php":statusPath);
  esp_http_client_config_t c{};
  c.url=url;
  if (vpn::enabled()) {
    if (!vpn::bindHub(r.iface)) return r.fail(stage,"VPN route missing",-1);
    c.if_name=&r.iface;
  }
  trust::configure(c);
  if (site.tlsName[0]) c.common_name=site.tlsName;
  c.addr_type=HTTP_ADDR_TYPE_INET;
  // Observed successful tunnel opens near 3.9 s exceed the old 3 s poll limit.
  c.timeout_ms=login?15000:syncRequested?9000:vpn::enabled()?5000:3000;
  if (login) c.buffer_size=4096; // Keep the login cookie headers together.
  c.keep_alive_enable=true;
  c.disable_auto_redirect=true;
  c.event_handler=header;
  c.user_data=&r;
  c.method=(login||command)?HTTP_METHOD_POST:HTTP_METHOD_GET;
  const uint32_t station=uint32_t(WiFi.localIP());
  const bool sameRoute=station && station==r.station && vpn::enabled()==r.tunneled &&
      (!vpn::enabled() || !strcmp(r.iface.ifr_name,r.bound));
  const bool reuse=!login && r.client &&
      withinLease(r.reusable,millis()-r.drainedAt,sameRoute);
  if (!reuse) r.reset();
  r.start=millis();
  r.stage=stage;
  r.reused=reuse;
  r.reusable=false;
  if (reuse) {
    r.issued.wipe();
    r.closeRequested=r.stream=false;
    esp_http_client_set_timeout_ms(r.client,c.timeout_ms);
    esp_http_client_delete_header(r.client,"Cookie");
    esp_http_client_delete_header(r.client,"Content-Type");
    if (esp_http_client_set_url(r.client,url)!=ESP_OK ||
        esp_http_client_set_method(r.client,c.method)!=ESP_OK) {
      r.reset();
      return openRequest(r,false,command,permissions);
    }
  } else {
    r.station=station;
    r.tunneled=vpn::enabled();
    strlcpy(r.bound,r.iface.ifr_name,sizeof r.bound);
    r.client=esp_http_client_init(&c);
  }
  auto h=r.client;
  if (!h) return r.fail(stage,"HTTP init failed",-1);
  if (login || command) {
    if (esp_http_client_set_header(h,"Content-Type","application/x-www-form-urlencoded")!=ESP_OK) return r.fail(stage,"Form setup failed",-1);
  }
  if (!login && session.valid()) {
    if (session.expired()) return r.fail(stage,"Session expired",-1);
    snprintf(r.cookie,sizeof r.cookie,"name=%s; cpass=%s; lexp=%s",session.name,session.token,session.expiry);
    if (esp_http_client_set_header(h,"Cookie",r.cookie)!=ESP_OK) return r.fail(stage,"Cookie setup failed",-1);
  }
  const char *body=login?form:command;
  int length=body?strlen(body):0;
  int rc=esp_http_client_open(h,length);
  r.opened=millis()-r.start;
  if (rc!=ESP_OK && reuse && !command) {
    r.reset();
    return openRequest(r,false,nullptr,permissions);
  }
  if (permissions || login || rc!=ESP_OK) tlsMemory::report();
  if (rc!=ESP_OK) {
    int result=r.fail(stage,login?"Login connection failed":
      permissions?"Permission connection failed":command?"Command connection failed":"Status connection failed",rc);
    esp_http_client_cleanup(h);
    r.client=nullptr;
    if (!command) trust::inspect(c);
    return result;
  }
  if (!configured() || !vpn::ready()) return r.fail(stage,"VPN unavailable",-1);
  if (body) {
    rc=esp_http_client_write(h,body,length);
    if (rc!=length) return r.fail(stage,login?"Login send failed":"Command send failed",rc);
  }
  rc=esp_http_client_fetch_headers(h);
  if (rc<0 && reuse && !command) {
    r.reset();
    return openRequest(r,false,nullptr,permissions);
  }
  r.headers=millis()-r.start;
  if (rc<0) return r.fail(stage,login?"Login response failed":
    permissions?"Permission response failed":command?"Command response failed":"Status response failed",rc);
  if (login || permissions) Serial0.printf("Hub %s HTTP %d\n",stage,esp_http_client_get_status_code(h));
  return esp_http_client_get_status_code(h);
}

bool matches(const cJSON *v) {
  return (cJSON_IsString(v) && !strcmp(v->valuestring,id)) ||
         (cJSON_IsNumber(v) && v->valuedouble==hubNode());
}
// AllScan wraps the callsign, frequency and location in one HTML anchor.
// Keep just the first visible token, never the anchor or its attributes.
constexpr const char *callStart(const char *s) {
  while (*s) {
    if (*s=='<') {
      while (*s && *s!='>') ++s;
      if (*s) ++s;
    } else if (*s==' ' || *s=='\t' || *s=='\n' || *s=='\r') ++s;
    else break;
  }
  return s;
}
constexpr int callLength(const char *s) {
  int i=0;
  while (s[i]>' ' && s[i]!='<' && s[i]!='&' && i<14) ++i;
  return i;
}
static_assert(callLength(callStart(" <a href='url'>N0CALL 147.510</a>"))==6 &&
              callLength(callStart("<a>W8MW</a>"))==4 && !*callStart("<a>"));

// The worker can fetch several times per job. Always write to the bank
// opposite the published snapshot, sized independently of favorite capacity.
Link *banks[2]{};
int bankSizes[2]{};
Link *linkBuffer(int size) {
  int b=published.links==banks[0]?1:0;
  if (size>bankSizes[b]) {
    auto next=static_cast<Link*>(ps_calloc(size,sizeof(Link)));
    if (!next) return nullptr;
    free(banks[b]);
    banks[b]=next;
    bankSizes[b]=size;
  }
  return banks[b];
}
const char *parseNodes(const char *line) {
  // Events are complete replacements, including an empty link list.
  snapshot.links=nullptr;
  snapshot.count=-1;
  snapshot.active=snapshot.spokes=0;
  snapshot.rx=snapshot.tx=manualLinked=false;
  memset(snapshot.modes,0,sizeof snapshot.modes);
  cJSON *root=cJSON_ParseWithOpts(line,nullptr,true);
  if (!root) return "Invalid status data";
  auto node=cJSON_GetObjectItemCaseSensitive(root,id);
  auto links=cJSON_GetObjectItemCaseSensitive(node,"remote_nodes");
  bool ok=cJSON_IsObject(root) && cJSON_GetArraySize(root)==1 &&
    matches(cJSON_GetObjectItemCaseSensitive(node,"node")) && cJSON_IsArray(links);
  if (ok) {
    Link *rows=linkBuffer(cJSON_GetArraySize(links));
    snapshot.links=rows;
    snapshot.count=0;
    String seen="|";
    cJSON *row;
    cJSON_ArrayForEach(row,links) {
      auto field=[&](const char *key)->String {
        auto v=cJSON_GetObjectItemCaseSensitive(row,key);
        if (cJSON_IsString(v)) return String(v->valuestring);
        if (cJSON_IsNumber(v)) return String(v->valueint);
        return "";
      };
      snapshot.rx|=field("cos_keyed")=="1";
      snapshot.tx|=field("tx_keyed")=="1";
      String n=field("node");
      if (!n.length() || n=="1" || field("info")=="NO CONNECTION" ||
          n.indexOf('|')>=0 || seen.indexOf("|"+n+"|")>=0) continue;
      seen+=n+"|";
      if (rows) {
        Link &item=rows[snapshot.count];
        item={};
        n.toCharArray(item.node,sizeof item.node);
        item.mode=field("mode").charAt(0);
        auto info=cJSON_GetObjectItemCaseSensitive(row,"info");
        const char *call=callStart(cJSON_IsString(info)?info->valuestring:"");
        memcpy(item.call,call,callLength(call));
        if (!item.call[0] || !strcmp(item.call,"-")) {
          for (int j=0;j<catalog.size;++j)
            if (n==String(catalog.rows[j].node))
              strlcpy(item.call,catalog.rows[j].call,sizeof item.call);
        }
      }
      ++snapshot.count;
      snapshot.spokes|=spokeBit(parseNumber(n.c_str()));
      if (pending.manual && n==String(pending.target)) manualLinked=true;
      for (int i=0;i<catalog.size;++i) if (allowed(catalog.rows[i].node) &&
          n==String(catalog.rows[i].node)) {
        snapshot.active|=1u<<i;
        snapshot.modes[i]=field("mode").charAt(0);
      }
    }
  }
  cJSON_Delete(root);
  return ok?"Node verified":"Wrong node or format";
}

enum class Watch { Once, Manual, Remove, Target };
struct Confirmation {
  Watch kind=Watch::Once;
  unsigned bit=0;
};

constexpr bool pendingLink(bool present,char mode) {
  return !present || mode=='C';
}
static_assert(pendingLink(false,0) && pendingLink(true,'C') &&
              !pendingLink(true,'R') && !pendingLink(true,'T'));

bool keepReading(Confirmation watch) {
  if (watch.kind==Watch::Once || snapshot.count<0 ||
      !retained(requiredSpokes,snapshot.spokes)) return false;
  requiredSpokes|=snapshot.spokes;
  if (watch.kind==Watch::Manual)
    return manualLinked!=(pending.action==Action::Connect);
  if (watch.kind==Watch::Remove)
    return catalog.sameNodes(published.favorites) &&
           (snapshot.active&~watch.bit)==expected && (snapshot.active&watch.bit);
  for (int i=0;i<catalog.size;++i)
    if (catalog.rows[i].node==pending.target)
      return pendingLink(snapshot.active&(1u<<i),snapshot.modes[i]);
  return false;
}

const char *readEvents(esp_http_client_handle_t h,char *line,size_t limit,Confirmation watch,bool follow=false) {
  char chunk[256];
  size_t used=0;
  bool nodes=false;
  uint32_t since=millis();
  unsigned events=0;
  uint32_t first=0;
  auto fail=[](const char *reason){ snapshot.count=-1; return reason; };
  // Once AllScan reports a link in progress, allow two more seconds for
  // the 500 ms status feed to settle before paying for another TLS open.
  uint32_t window=2000;
  while (follow ? millis()-since<window :
         events ? millis()-first<window : millis()-since<(syncRequested?12000u:3000u)) {
    int n;
    if (follow && remaining) {
      n=remaining;
      memcpy(chunk,remainder,n);
      remaining=0;
    } else n=esp_http_client_read(h,chunk,sizeof chunk);
    if (n==-ESP_ERR_HTTP_EAGAIN) continue;
    if (n<0) return fail("Status network error");
    if (!n) break;
    for (int i=0;i<n;++i) {
      char ch=chunk[i];
      if (ch=='\r') continue;
      if (ch!='\n') {
        if (!ch || used+1>=limit) return fail("Status too large");
        line[used++]=ch;
        continue;
      }
      line[used]=0;
      used=0;
      if (!strcmp(line,"event: errMsg")) return fail("AllScan read denied");
      if (!strncmp(line,"event:",6)) nodes=!strcmp(line,"event: nodes");
      else if (nodes && !strncmp(line,"data:",5)) {
        nodes=false;
        const char *result=parseNodes(line+5);
        if (snapshot.count<0) return result;
        if (!events++) first=millis();
        bool wait=keepReading(watch);
        if (watch.kind!=Watch::Once)
          Serial0.printf("Hub stream event %u at %lu ms %s\n",events,
                         (unsigned long)(millis()-since),wait?"pending":"stop");
        if (!wait) {
          if (!follow && h==live.client) {
            remaining=n-i-1;
            memcpy(remainder,chunk+i+1,remaining);
          }
          return result;
        }
        if (watch.kind==Watch::Target)
          for (int j=0;j<catalog.size;++j)
            if (catalog.rows[j].node==pending.target && snapshot.modes[j]=='C') window=4000;
        // Continue in this chunk so adjacent nodes events are never lost.
      }
      else if (!*line) nodes=false;
    }
  }
  if (!events) return fail("Status timed out");
  Serial0.println("Hub stream pending - final status GET");
  return "Awaiting link";
}

// Public status is readable without signing in. Verify control permission
// separately on the hub's own TouchGUI before reporting a restored login.
const char *textField(cJSON *row,const char *key) {
  auto v=cJSON_GetObjectItemCaseSensitive(row,key);
  return cJSON_IsString(v)?v->valuestring:"";
}
bool parseChannels(cJSON *items,Catalog &out) {
  if (!cJSON_IsArray(items) || cJSON_GetArraySize(items)>capacity) return false;
  cJSON *row;
  cJSON_ArrayForEach(row,items) {
    auto &c=out.rows[out.size++];
    c.node=parseNumber(textField(row,"node"));
    if (c.node<2) return false;
    String call=textField(row,"call");
    call.trim();
    call.toCharArray(c.call,sizeof c.call);
  }
  return true;
}
int permission(const char *&reason) {
  Request &r=channel;
  int code;
  if (consumePrepared && freshPermission(preparedCode,millis()-preparedAt)) {
    consumePrepared=false;
    code=preparedCode;
    Serial0.printf("Hub permission head start age=%lu ms\n",(unsigned long)(millis()-preparedAt));
  } else {
    if (consumePrepared) r.reset();
    consumePrepared=false;
    code=openRequest(r,false,nullptr,true);
  }
  if (code==401 || code==403) { reason="Permission denied"; return -2; }
  if (code!=200) {reason=r.failure;return -1;}
  constexpr int limit=65536;
  char *page=static_cast<char*>(ps_malloc(limit+1));
  if (!page) return -1;
  int used=0, result=-1;
  bool drained=false;
  uint32_t start=millis();
  while (used<limit && millis()-start<12000) {
    int want=min(1024,limit-used);
    int n=esp_http_client_read(r.client,page+used,want);
    drained=n>=0 && n<want;
    if (n<=0) break;
    used+=n;
    if (drained && esp_http_client_is_complete_data_received(r.client)) break;
  }
  page[used]=0;
  do {
    char *cfg=strstr(page,"window.simpleConfig = {");
    if (!cfg || !strstr(cfg,"</script>")) break;
    char *data=strstr(cfg,"channels:");
    char expectedNode[40];
    snprintf(expectedNode,sizeof expectedNode,"localNode: \"%s\"",id);
    if (!data || !strstr(cfg,expectedNode)) break;
    int access=strstr(cfg,"canModify: true,")?1:strstr(cfg,"canModify: false,")?0:-1;
    if (access<0) break;
    const char *end=nullptr;
    cJSON *array=cJSON_ParseWithOpts(data+9,&end,false);
    Catalog next{};
    if (array && parseChannels(array,next)) {
      catalog=next;
      result=access;
    }
    cJSON_Delete(array);
  } while(false);
  free(page);
  finishFinite(r,used,drained);
  if (result==1 && r.issued.valid() && !r.issued.expired()) session=r.issued;
  return result;
}
char *encode(char *dest,const char *p);
void prepareLogin(const char *name,const char *pass) {
  strcpy(form,"name=");
  char *p=encode(form+5,name);
  strcpy(p,"&pass=");
  p=encode(p+6,pass);
  strcpy(p,vehicle::enabled()?"&Submit=Log+In&remember=1":"&Submit=Log+In");
}
bool loginBlocked=false, restoredSession=false;
constexpr bool retrySaved(bool restored,bool enabled,bool stored,bool blocked,Action action) {
  return restored && enabled && stored && !blocked && action==Action::None;
}
static_assert(retrySaved(true,true,true,false,Action::None));
static_assert(!retrySaved(false,true,true,false,Action::None));
static_assert(!retrySaved(true,true,true,true,Action::None));
static_assert(!retrySaved(true,true,false,false,Action::None));
static_assert(!retrySaved(true,false,true,false,Action::None));
static_assert(!retrySaved(true,true,true,false,Action::DropFavorites));

bool rejectSession() {
  bool retry=retrySaved(restoredSession,vehicle::enabled(),vehicle::hasLogin(),loginBlocked,pending.action);
  restoredSession=false;
  session.wipe();
  rejected=true;
  savePending=false;
  if (!retry) return false;
  vehicle::Login login{};
  if (!vehicle::readLogin(login)) return false;
  Serial0.println("Hub Auth saved session rejected - one login attempt");
  prepareLogin(login.user,login.pass);
  checkAccess=true;
  return true;
}
// AllScan sends nodes only on changes and nodetimes every half second.
// Drain queued events through a quiet boundary, retaining the last verified
// snapshot only when the same hub is still emitting valid heartbeats.
bool pollFeed() {
  if (syncRequested || pending.action!=Action::None || !dashboardFeed ||
      !live.client || published.count<0 || millis()-feedAt>8000 ||
      live.station!=uint32_t(WiFi.localIP()) || live.tunneled!=vpn::enabled()) return false;
  ifreq iface{};
  if (vpn::enabled() && (!vpn::bindHub(iface) || strcmp(iface.ifr_name,live.bound))) return false;
  constexpr size_t limit=32768;
  char *line=static_cast<char*>(ps_malloc(limit));
  if (!line) return false;
  snapshot=published;
  enum { Other, Nodes, Times } event=Other;
  size_t used=0;
  bool ok=false, seen=false, invalid=false;
  char chunk[256];
  uint32_t start=millis();
  esp_http_client_set_timeout_ms(live.client,100);
  while (!invalid && millis()-start<1250) {
    int n=remaining;
    if (n) { memcpy(chunk,remainder,n); remaining=0; }
    else n=esp_http_client_read(live.client,chunk,sizeof chunk);
    if (n==-ESP_ERR_HTTP_EAGAIN) {
      if (seen && !used && event==Other) { ok=true; break; }
      continue;
    }
    if (n<=0) break;
    for (int i=0;i<n;++i) {
      char c=chunk[i];
      if (c=='\r') continue;
      if (c!='\n') {
        if (!c || used+1>=limit) { invalid=true; break; }
        line[used++]=c;
        continue;
      }
      line[used]=0;
      used=0;
      if (!strcmp(line,"event: errMsg")) { invalid=true; break; }
      if (!strncmp(line,"event:",6)) {
        event=!strcmp(line,"event: nodes")?Nodes:!strcmp(line,"event: nodetimes")?Times:Other;
      } else if (!*line) event=Other;
      else if (event!=Other && !strncmp(line,"data:",5)) {
        if (event==Nodes) {
          parseNodes(line+5);
          invalid=snapshot.count<0;
        } else {
          auto root=cJSON_ParseWithOpts(line+5,nullptr,true);
          auto node=cJSON_GetObjectItemCaseSensitive(root,id);
          invalid=!matches(cJSON_GetObjectItemCaseSensitive(node,"node"));
          cJSON_Delete(root);
        }
        if (invalid) break;
        seen=true;
        event=Other;
      }
    }
  }
  free(line);
  if (!ok) { snapshot={}; snapshot.count=-1; return false; }
  feedAt=millis();
  Serial0.printf("Hub status feed reused ms=%lu\n",(unsigned long)(feedAt-start));
  return true;
}

const char *fetch(bool statusOnly=false,Confirmation watch={}) {
  snapshot={};
  snapshot.count=-1;
  manualLinked=false;
  if (WiFi.status()!=WL_CONNECTED) return "Wi-Fi offline";
  if (time(nullptr)<1735689600) {
    configTime(0,0,"time.cloudflare.com","pool.ntp.org");
    for (int i=0;i<80 && time(nullptr)<1735689600;++i) delay(100);
    esp_sntp_stop();
    if (time(nullptr)<1735689600) return "Clock sync failed";
  }
  if (!vpn::ready()) return "Waiting for VPN";
  if (dashboardFeed && !checkAccess && !restorePending && !rejected && !form[0] &&
      checkedAt && millis()-checkedAt<60000 && session.valid() && !session.expired() &&
      pollFeed()) return "Node verified";
  closeLive();
  if (restorePending && !form[0]) {
    restorePending=false;
    restoredSession=vehicle::load(session) && !session.expired();
    Serial0.printf("Hub Auth restore session=%d credentials=%d\n",restoredSession,vehicle::hasLogin());
    if (!restoredSession) {
      session.wipe();
      if (vehicle::hasLogin()) {
        if (loginBlocked) return "Check login in Web setup";
        vehicle::Login login{};
        if (!vehicle::readLogin(login)) return "Check login in Web setup";
        prepareLogin(login.user,login.pass);
      } else if (vehicle::saved()) rejected=true;
    }
    checkAccess=true;
  }
  // Retry only a cached session, never a submitted login or a node command.
  for (;;) {
    if (form[0]) {
      Request login;
      int code=openRequest(login,true);
      explicit_bzero(form,sizeof form);
      if ((code!=302 && code!=303) || !login.issued.valid()) {
        session.wipe();
        if (code<0) return login.failure?login.failure:"Login network error";
        if (vehicle::hasLogin()) {
          loginBlocked=true;
          return "Login failed - check Web setup";
        }
        return (code==302 || code==303)?"Login cookies missing":"Login rejected";
      }
      loginBlocked=false;
      session=login.issued;
      rejected=false;
      checkAccess=true;
      savePending=true;
    }
    if (session.valid() && session.expired() && rejectSession()) continue;
    // Always recheck access and the catalog before control. A read-only
    // confirmation can reuse this job's catalog until the normal sync is due.
    if ((!statusOnly && syncRequested) || checkAccess || !checkedAt || millis()-checkedAt>60000) {
      auto before=atoll(session.expiry);
      const char *reason=nullptr;
      int access=permission(reason);
      if (access==-2 && session.valid() && rejectSession()) continue;
      if (access<0) {
        checkAccess=true;
        return reason?reason:"Favorites sync failed - Refresh";
      }
      checkedAt=millis();
      checkAccess=false;
      if (session.valid() && !access && rejectSession()) continue;
      Serial0.println(access && session.valid()?"Hub Auth permission granted":"Hub Auth guest");
      if (session.valid()) savePending|=before!=atoll(session.expiry);
    }
    snapshot.favorites=catalog;
    // Open a fresh status stream for every control preflight, including
    // each intermediate switch. Reserve the permission socket for POST.
    bool background=!syncRequested && pending.action==Action::None && session.valid() &&
                    !rejected && !channel.client;
    bool split=pending.action!=Action::None && !statusOnly && channel.reusable &&
               ESP.getMaxAllocHeap()>=24576;
    Request &r=(background || split)?live:channel;
    int code=openRequest(r,false);
    if (code<0) return r.failure?r.failure:"Status network error";
    if (code!=200 || !r.stream) {
      if (code==401 || code==403 || (code>=300 && code<400)) {
        if (session.valid() && rejectSession()) continue;
      }
      return "Check AllScan access";
    }
    constexpr size_t capacity=32768;
    char *line=static_cast<char*>(ps_malloc(capacity));
    if (!line) return "PSRAM unavailable";
    // A live event stream never ends. Bound waits for a partial block,
    // keeping the overall event deadline when the next packet is late.
    esp_http_client_set_timeout_ms(r.client,pending.action==Action::None?250:80);
    const char *result=readEvents(r.client,line,capacity,watch);
    free(line);
    // reset() wipes issued. Accept renewal only from a verified hub response.
    if (snapshot.count>=0 && !rejected && session.valid() && vehicle::enabled() &&
        r.issued.valid() && !r.issued.expired() &&
        atoll(r.issued.expiry)>atoll(session.expiry)) {
      session=r.issued;
      savePending=true;
    }
    if ((background || split) && snapshot.count>=0 && !rejected) {
      r.finish();
      dashboardFeed=background;
      feedAt=millis();
    }
    else r.reset();
    if (snapshot.count<0) return result;
    if (rejected) return "Sign in again / check permissions";
    if (session.valid() && vehicle::enabled()) {
      if (savePending) {
        savePending=false;
        if (!vehicle::save(session)) return "Login not saved";
        return "Encrypted login saved";
      }
    }
    return result;
  }
}
// This is the only command transport. Never accept arbitrary node IDs or
// enable the server's disconnect-all options, even when replacing a favorite.
bool sendOne(unsigned node,Action action) {
  if (checkAccess || !session.valid() || snapshot.count<0 || !allowed(node) ||
      WiFi.status()!=WL_CONNECTED) return false;
  bool listed=false;
  for (int i=0;i<catalog.size;++i) listed|=catalog.rows[i].node==node;
  if (pending.manual) {
    if (pending.target!=node || pending.action!=action || pending.dropMask) return false;
  } else if (!listed || !catalog.sameNodes(published.favorites)) return false;
  const char *verb=action==Action::Connect?"connect":action==Action::Monitor?"monitor":
                   action==Action::Drop?"disconnect":nullptr;
  if (!verb) return false;
  char body[160];
  snprintf(body,sizeof body,
    "localnode=%s&remotenode=%u&button=%s&perm=false&autodisc=false&automondisc=false",
    id,node,verb);
  Request &r=channel;
  acceptedByHub=false;
  if (openRequest(r,false,body)!=200) return false;
  char reply[256]{};
  int n=esp_http_client_read(r.client,reply,sizeof reply-1);
  finishFinite(r,n,n>=0 && n<int(sizeof reply-1));
  char connected[48];
  snprintf(connected,sizeof connected,"Connect %s to ",id);
  const char *prefix=action==Action::Connect?connected:
    action==Action::Monitor?"Monitor ":"Disconnect ";
  const bool accepted=n>0 && !strncmp(reply,prefix,strlen(prefix));
  if (accepted && (action!=Action::Drop || pending.manual ||
      (!pending.target && __builtin_popcount(expected & pending.dropMask)==1)))
    acceptedByHub=true;
  Serial0.printf("Hub command %s after %lu ms\n",accepted?"accepted":"unconfirmed",
                 (unsigned long)(millis()-commandStart));
  return accepted;
}

// A terminal action can follow the preflight stream, since its requested
// change was absent in that first snapshot. Never use it to authorize a
// subsequent command. A silent or closed feed gets a new read-only GET.
const char *confirm(Confirmation watch) {
  if (!live.client) return fetch(true,watch);
  snapshot.count=-1;
  char *line=static_cast<char*>(ps_malloc(32768));
  const char *result=line?readEvents(live.client,line,32768,watch,true):"PSRAM unavailable";
  free(line);
  closeLive();
  if (snapshot.count<0 && (!strcmp(result,"Status timed out") ||
                           !strcmp(result,"Status network error"))) return fetch(true);
  return result;
}

const char *execute() {
  const char *status=fetch();
  if (pending.action==Action::None || snapshot.count<0) return status;
  if (!session.valid()) return "Sign in first";
  if (!catalog.sameNodes(published.favorites)) return "Favorites changed - retry";
  if (snapshot.active!=expected || !retained(requiredSpokes,snapshot.spokes))
    return "Links changed - retry";
  requiredSpokes|=snapshot.spokes;
  if (pending.manual) {
    bool connect=pending.action==Action::Connect;
    if (connect==manualLinked) return connect?"Already linked":"Node not linked";
    if (!sendOne(pending.target,pending.action)) return "Manual request unconfirmed";
    for (int pass=0;pass<2;++pass) {
      status=pass?fetch(true):confirm({Watch::Manual});
      if (snapshot.count<0) return status;
      if (!retained(requiredSpokes,snapshot.spokes)) return "Check protected links";
      if (manualLinked==connect) break;
    }
    if (manualLinked!=connect) return "Sent - check link status";
    return connect?"Manual node linked":"Manual node disconnected";
  }
  for (int i=0;i<catalog.size;++i) {
    unsigned bit=1u<<i;
    bool removing=pending.dropMask&bit;
    if (!removing) continue;
    if (!sendOne(catalog.rows[i].node,Action::Drop)) return "Drop unconfirmed";
    expected&=~bit;
    // Only retry the status read if the removed favorite is still present.
    // A further command requires a fresh catalog and permission check.
    bool more=pending.target || (expected & pending.dropMask);
    for (int pass=0;pass<2;++pass) {
      status=pass?fetch(true):more?fetch(false,{Watch::Remove,bit}):
             confirm({Watch::Remove,bit});
      if (snapshot.count<0) return status;
      if (!catalog.sameNodes(published.favorites)) return "Favorites changed - stopped";
      if ((snapshot.active&~bit)!=expected || !retained(requiredSpokes,snapshot.spokes))
        return "Switch stopped - check links";
      requiredSpokes|=snapshot.spokes;
      if (!(snapshot.active&bit)) break;
    }
    if (snapshot.active!=expected) return "Disconnect unconfirmed - check links";
    if (more && (!session.valid() || checkAccess)) return "Sign in first";
  }
  if (!pending.target) return pending.action==Action::Drop?"Favorite disconnected":"Favorites disconnected";
  if (!sendOne(pending.target,pending.action)) return "Request unconfirmed";
  for (int pass=0;pass<2;++pass) {
    status=pass?fetch(true):confirm({Watch::Target});
    if (snapshot.count<0) return status;
    if (!retained(requiredSpokes,snapshot.spokes)) return "Check protected links";
    for (int i=0;i<catalog.size;++i) if (catalog.rows[i].node==pending.target &&
        (snapshot.active&(1u<<i))) {
      if (snapshot.modes[i]=='C') break;
      return snapshot.modes[i]=='R'?"Monitoring":"Connected";
    }
  }
  return "Link unconfirmed - check Links";
}
constexpr bool reconnecting(bool valid,bool rejectedLogin,bool needsAccess,int count) {
  return valid && !rejectedLogin && (needsAccess || count<0);
}
static_assert(reconnecting(true,false,false,-1));
static_assert(reconnecting(true,false,true,-1));
static_assert(!reconnecting(true,false,false,0));
static_assert(!reconnecting(false,false,false,-1));
static_assert(!reconnecting(true,true,true,-1));

void worker(void *) {
  uint32_t start=commandStart;
  snapshot.status=execute();
  consumePrepared=false;
  if (!dashboardFeed || snapshot.count<0) closeLive();
  if (!channel.reusable || !acceptedByHub || snapshot.count<0 || !session.valid() ||
      checkAccess || rejected) channel.reset();
  acceptedByHub=false;
  if (pending.action!=Action::None) {
    const char *verb=pending.action==Action::Connect?"connect":pending.action==Action::Monitor?"monitor":
                     pending.action==Action::Drop?"disconnect":"disconnect-favorites";
    Serial0.printf("Hub control %s elapsed %lu ms\n",verb,(unsigned long)(millis()-start));
    if (snapshot.count<0) snapshot.favorites=published.favorites;
  }
  explicit_bzero(form,sizeof form);
  bool usable=session.valid() && !session.expired() && !rejected;
  snapshot.signedIn=usable && !checkAccess && snapshot.count>=0;
  snapshot.reconnecting=reconnecting(usable,rejected,checkAccess,snapshot.count);
  if (snapshot.reconnecting) {
    snapshot.favorites=published.favorites;
    Serial0.printf("Hub reconnecting - %s\n",snapshot.status);
  } else if (published.signedIn!=snapshot.signedIn || published.reconnecting || syncRequested)
    Serial0.println(snapshot.signedIn?"Hub Dashboard signed in":"Hub Dashboard not signed in");
  published=snapshot;
  running.store(false);
  vTaskDelete(nullptr);
}
void launch(Plan job={},bool sync=true,uint32_t started=millis()) {
  commandStart=started;
  syncRequested=sync;
  pending=job;
  snapshot={};
  snapshot.count=-1;
  running.store(true);
  if (xTaskCreate(worker,"allscan",14336,nullptr,1,nullptr)!=pdPASS) {
    explicit_bzero(form,sizeof form);
    channel.reset();
    consumePrepared=false;
    snapshot.status="Low memory";
    published=snapshot;
    running.store(false);
  }
}
void prepareWorker(void*) {
  closeLive();
  preparedCode=openRequest(channel,false,nullptr,true);
  preparedAt=millis();
  ready.store(true);
  vTaskDelete(nullptr);
}
void submit(Plan job) {
  if (!preparing) return launch(job);
  requested=job;
  commandStart=millis();
  submitted=true;
}
char *encode(char *dest,const char *p) {
  constexpr char hex[]="0123456789ABCDEF";
  while (*p) {
    unsigned char v=*p++;
    *dest++='%';
    *dest++=hex[v>>4];
    *dest++=hex[v&15];
  }
  *dest=0;
  return dest;
}
} // namespace
bool busy() { return running.load(); }
bool verifying() { return acceptedByHub.load(); }

void prepareControl() {
  if (busy() || !published.signedIn || published.count<0 || !vpn::ready() ||
      !session.valid() || session.expired() || checkAccess || form[0]) return;
  pending={};
  syncRequested=true;
  abandoned=submitted=false;
  ready.store(false);
  preparing=true;
  running.store(true);
  if (xTaskCreate(prepareWorker,"hub-read",14336,nullptr,1,nullptr)!=pdPASS) {
    preparing=false;
    running.store(false);
  }
}

void serviceControl(bool selecting,bool onDashboard) {
  if (!preparing) {
    if (!busy() && dashboardFeed && (!onDashboard || !vpn::ready() ||
        WiFi.status()!=WL_CONNECTED || millis()-feedAt>8000)) closeLive();
    if (!busy() && channel.client && (!vpn::ready() || WiFi.status()!=WL_CONNECTED ||
        millis()-channel.drainedAt>=3000)) channel.reset();
    return;
  }
  if (!selecting && !submitted) abandoned=true;
  if (!ready.load()) return;
  const bool fresh=freshPermission(preparedCode,millis()-preparedAt);
  const auto step=handoff(abandoned,submitted,fresh,WiFi.status()==WL_CONNECTED &&
      vpn::ready() && session.valid() && !session.expired() && !trust::pending());
  if (step==Step::Wait) return;
  preparing=false;
  if (step==Step::Execute) {
    if (!fresh) channel.reset();
    consumePrepared=fresh;
    launch(requested,true,commandStart);
    return;
  }
  channel.reset();
  running.store(false);
}
const Snapshot &view() { return published; }
void clear() {
  if (busy()) return;
  channel.reset();
  closeLive();
  session.wipe();
  explicit_bzero(form,sizeof form);
  published={};
  restoredSession=restorePending=checkAccess=rejected=savePending=false;
}
void login(const char *name,const char *pass) {
  if (busy() || strlen(name)>32 || strlen(pass)>63) return;
  clear();
  prepareLogin(name,pass);
  launch();
}
void control(int index,Action action,bool replace) {
  if ((busy() && (!preparing || submitted || abandoned)) || !published.signedIn || published.count<0) return;
  expected=published.active;
  requiredSpokes=published.spokes;
  Plan job=plan(published.favorites,expected,index,action,replace);
  if (job.dropMask || job.target) submit(job);
}
void resumeVehicle() {
  if (busy() || !vehicle::enabled()) return;
  clear();
  restorePending=true;
  launch();
}
void manual(unsigned node,Action action) {
  if ((busy() && (!preparing || submitted || abandoned)) || !published.signedIn || published.count<0) return;
  Plan job=manualPlan(node,action);
  if (!job.target) return;
  expected=published.active;
  requiredSpokes=published.spokes;
  submit(job);
}
void refresh(bool sync) { if (!busy()) launch({},sync); }
}
