#include "trust.h"
#include "vehicle.h"
#include "vpn.h"
#include <esp_crt_bundle.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>

namespace trust {
namespace {
char candidate[65]{};
bool refused=false;
bool pinned(){ return !strncmp(site.certificate,"sha256:",7); }

constexpr uint32_t allowed=MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_CN_MISMATCH;
enum class Decision { Reject, Prompt, Allow };
constexpr Decision decide(bool probe,bool matches,uint32_t flags) {
  if (flags & ~allowed) return Decision::Reject;
  return !probe && matches ? Decision::Allow : Decision::Prompt;
}
static_assert(decide(true,true,0)==Decision::Prompt);
static_assert(decide(false,false,0)==Decision::Prompt);
static_assert(decide(false,true,allowed)==Decision::Allow);
static_assert(decide(false,true,MBEDTLS_X509_BADCERT_EXPIRED)==Decision::Reject);
static_assert(decide(true,false,MBEDTLS_X509_BADCERT_FUTURE)==Decision::Reject);

// A probe sends no HTTP data. Its verifier always fails the handshake.
// On subsequent connections only the exact approved leaf can authenticate.
int verify(void *probe,mbedtls_x509_crt *crt,int depth,uint32_t *flags) {
  if (depth!=0) return 0;
  uint8_t bytes[32];
  if (!crt || !crt->raw.p || !crt->raw.len ||
      mbedtls_sha256(crt->raw.p,crt->raw.len,bytes,0)!=0)
    return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
  char hex[65];
  for (int i=0;i<32;++i) snprintf(hex+2*i,3,"%02x",bytes[i]);
  // An explicit leaf pin replaces issuer and DNS checks only.
  auto decision=decide(probe!=nullptr,pinned() && !strcmp(site.certificate+7,hex),*flags);
  if (decision==Decision::Reject) return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
  if (decision==Decision::Allow) {
    *flags &= ~allowed;
    return 0;
  }
  if (!refused) memcpy(candidate,hex,sizeof candidate);
  *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
  return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
}
esp_err_t attach(void *raw,bool probe) {
  auto cfg=static_cast<mbedtls_ssl_config*>(raw);
  if (!cfg || esp_crt_bundle_attach(raw)!=ESP_OK) return ESP_FAIL;
  mbedtls_ssl_conf_authmode(cfg,MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_verify(cfg,verify,probe?candidate:nullptr);
  return ESP_OK;
}
esp_err_t inspectOnly(void *raw){return attach(raw,true);}
esp_err_t checkPin(void *raw){return attach(raw,false);}
}
void configure(esp_http_client_config_t &c) {
  if (pinned()) c.crt_bundle_attach=checkPin;
  else if (site.certificate[0]) c.cert_pem=site.certificate;
  else c.crt_bundle_attach=esp_crt_bundle_attach;
}
void inspect(esp_http_client_config_t &original) {
  if (refused || site.certificate[0] || !vpn::ready()) return;
  esp_http_client_config_t probe{};
  probe.url=original.url;
  probe.if_name=original.if_name;
  probe.common_name=original.common_name;
  probe.addr_type=HTTP_ADDR_TYPE_INET;
  probe.crt_bundle_attach=inspectOnly;
  probe.timeout_ms=8000;
  probe.disable_auto_redirect=true;
  auto client=esp_http_client_init(&probe);
  if (!client) return;
  esp_http_client_open(client,0);
  esp_http_client_cleanup(client);
}
const char *pending(){return candidate[0]?candidate:nullptr;}
bool changed(){return pinned() && pending();}
void decline(){candidate[0]=0;refused=true;}
bool accept(Preferences &store) {
  if (!pending() || !vpn::ready()) return false;
  static Site next;
  next=site;
  snprintf(next.certificate,sizeof next.certificate,"sha256:%s",candidate);
  // Bind first-time setup credentials to the approved site. Never carry
  // an existing account over to a replacement certificate.
  bool replacement=changed();
  bool keep=!replacement && vehicle::hasLogin();
  bool car=vehicle::enabled();
  vehicle::Login login{};
  if (keep && !vehicle::readLogin(login)) return false;
  if (replacement && !vehicle::forget()) return false;
  if (store.putBytes("site",&next,sizeof next)!=sizeof next) return false;
  site=next;
  candidate[0]=0;
  return !keep || (vehicle::replace(login) && vehicle::enable(car));
}
}
