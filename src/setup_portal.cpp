#include "setup_portal.h"
#include "vpn.h"
#include "hub.h"
#include "vehicle.h"
#include "qrcodegen.h"
#include <WiFi.h>
#include <WebServer.h>
#include <esp_random.h>
#include <esp_wifi.h>

namespace portal {
namespace {
const IPAddress gateway(192,168,4,1);
WebServer server(gateway,80);
Preferences *prefs;
char token[33];
uint32_t opened, submitted;
bool hasWifi, switchFav;
uint8_t light;
bool rotated;
void stationEvent(arduino_event_id_t event,arduino_event_info_t info) {
  if (event==ARDUINO_EVENT_WIFI_AP_STACONNECTED) Serial0.println("Setup associated");
  if (event==ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED) Serial0.println("Setup DHCP assigned");
  if (event==ARDUINO_EVENT_WIFI_AP_STADISCONNECTED)
    Serial0.printf("Setup disconnected reason=%u\n",unsigned(info.wifi_ap_stadisconnected.reason));
}
constexpr char page[]=R"WEB(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>AllStar-CYD setup</title>
<style>
*{box-sizing:border-box}body{background:#081522;color:#eff7ff;font:16px system-ui;margin:0 auto;padding:24px 18px;max-width:520px}
h1{margin:6px 0 16px;font-size:30px}small{color:#68e9cf;font-weight:bold;letter-spacing:1px}
fieldset{background:#13293c;border:1px solid #29455a;border-radius:16px;padding:16px;margin:16px 0}
legend{font-weight:bold;color:#77efd8}label{display:block;margin:8px 0}
input,button,select,textarea{font:inherit;border:1px solid #48718a;border-radius:9px;padding:12px;width:100%;background:#081522;color:white;margin:6px 0}
input[type=checkbox]{width:20px;height:20px;vertical-align:middle;accent-color:#64ebcf}
button{background:#64ebcf;color:#082033;font-weight:bold;border:none;padding:16px}p{font-size:14px;color:#c1d8e7;line-height:1.45}
</style><small>COMMUNITY EDITION</small><h1>AllStar-CYD setup</h1>
<form action="/save" method="post" autocomplete="off">
<input type="hidden" name="token" value="@token">
<fieldset><legend>Wi-Fi</legend><p>@hint</p>
<label>Network name (SSID)<input name="ssid" maxlength="32" autocapitalize="none" spellcheck="false" @required></label>
<label>Wi-Fi password<input name="pass" type="password" minlength="8" maxlength="63" autocomplete="new-password" @required></label></fieldset>
<fieldset><legend>AllScan</legend>
<label>Local hub node<input name="node" inputmode="numeric" pattern="[1-9][0-9]{0,6}" required value="@node"></label>
<label><input type="checkbox" role="switch" name="ts" @ts> Use Tailscale</label>
<style>fieldset:has([name=ts]:checked) .direct,fieldset:not(:has([name=ts]:checked)) .tail{display:none}</style>
<div class="direct"><label>AllScan URL<input name="url" maxlength="112" placeholder="https://radio.example.org/allscan/" value="@direct" autocapitalize="none"></label></div>
<div class="tail"><label>Hub Tailscale IPv4 address<input name="ip" placeholder="100.x.y.z" value="@ip"></label>
<label>Controller name on Tailscale<input name="device" maxlength="32" value="@device" autocapitalize="none"></label>
<p>After restart scan the approval QR on the controller. Use the same tailnet as the hub. Allow TCP 443 to the hub. No auth key needed.</p></div>
<p>For a self-signed server, verify the SHA-256 fingerprint on the touchscreen after restart. No certificate upload is required.</p>
<details><summary>Advanced HTTPS trust</summary><p>Default is public CA verification. If needed, supply the DNS name on the certificate and paste a verified public CA or self-signed PEM certificate. Never enter a private key. Blank PEM keeps existing trust.</p>
<label>Certificate DNS name<input name="tls" value="@tls" maxlength="95"></label>
<textarea name="pem" rows="4" maxlength="2303" placeholder="-----BEGIN CERTIFICATE-----"></textarea>
<label><input type="checkbox" name="resetca"> Restore public CA trust</label></details>
<p>Changing the hub, trust or connection settings clears saved AllScan login. HTTPS and /allscan/ are required.</p>
</fieldset><fieldset><legend>AllScan login (optional)</legend>
<p>Use only on your private setup Wi-Fi. Enter both fields to save an encrypted login and turn on Vehicle Mode. Leave both blank to keep the login for this hub.</p>
<label>AllScan username<input name="asuser" maxlength="32" autocomplete="off" autocapitalize="none" spellcheck="false"></label>
<label>AllScan password<input name="aspass" type="password" maxlength="63" autocomplete="new-password"></label>
<label><input type="checkbox" name="car" @car> Vehicle Mode</label>
<p>Sign in automatically after restart. Turning this off pauses saved login. Use Forget AllScan login on the touchscreen to remove it.</p>
</fieldset><fieldset><legend>Which nodes should stay connected?</legend>
<p>The controller will never connect, monitor or disconnect these nodes. They remain visible in Links. The local hub is always protected.</p>
<label>Protected node numbers (optional)<textarea name="keep" maxlength="384" rows="3" placeholder="123451, 45678, 789012" spellcheck="false">@keep</textarea></label>
<p>Enter up to 32 exact numbers separated by commas, spaces or new lines. Leave blank to protect only the hub. This does not reconnect dropped links.</p>
@remove
<label><input type="checkbox" name="swap" @swap> Switch favorites on connect</label></fieldset>
<fieldset><legend>Display</legend>
<label><input type="checkbox" name="flip180" @flip> Rotate display 180&deg;</label>
<p>Flip the screen and touch controls to mount the USB-C port on the opposite side.</p>
<label>Brightness<select name="light"><option value="0" @l0>Day</option><option value="1" @l1>Dim</option><option value="2" @l2>Night</option></select></label></fieldset>
<button>Save &amp; restart</button><p>Setup Wi-Fi will disconnect. Check the touchscreen for connection status.</p></form></html>)WEB";

bool validHost(const String &h) {
  if (!h.length() || h.length()>95 || h.length()!=strlen(h.c_str())) return false;
  bool digits=true;
  int label=0;
  for (size_t i=0;i<h.length();++i) {
    char c=h[i];
    if (c=='.') {
      if (!label || h[i-1]=='-') return false;
      label=0;
    } else {
      if (!isAlphaNumeric(c) && !(c=='-' && label)) return false;
      if (!isDigit(c)) digits=false;
      if (++label>63) return false;
    }
  }
  if (!label || h.endsWith("-")) return false;
  IPAddress ip;
  return digits?(ip.fromString(h) && ip.toString()==h):h.indexOf('.')>0;
}
bool clean(const String &field,size_t lo,size_t hi) {
  if (field.length()<lo || field.length()>hi) return false;
  for (char c:field) if (uint8_t(c)<32 || c==127) return false;
  return true;
}
bool local() {
  String host=server.hostHeader();
  return (host=="192.168.4.1" || host=="192.168.4.1:80") &&
    server.client().localIP()==gateway;
}
void reply(int code,const String &body) {
  server.sendHeader("Cache-Control","no-store");
  server.sendHeader("Referrer-Policy","no-referrer");
  server.sendHeader("Content-Security-Policy","default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'");
  server.send(code,"text/html; charset=utf-8",body);
}
void form() {
  if (!local()) return reply(403,"Open http://192.168.4.1/");
  String html(page);
  html.replace("@token",token);
  html.replace("@node",site.node);
  String keep;
  for (unsigned n:hub::protection.nodes) if (n) {
    if (keep.length()) keep+=", ";
    keep+=String(n);
  }
  html.replace("@keep",keep);
  html.replace("@remove",keep.length()?
    "<label><input type=checkbox name=removeKeep> Allow removal of numbers I deleted from the protected list</label>":"");
  html.replace("@ts",site.tailscale?"checked":"");
  html.replace("@direct",configured() && !site.tailscale?String("https://")+site.host+"/allscan/":String(""));
  html.replace("@ip",site.tailscale?site.host:"");
  html.replace("@device",site.device[0]?site.device:"allstar-cyd");
  html.replace("@tls",site.tlsName);
  html.replace("@required",hasWifi?"":"required");
  html.replace("@hint",hasWifi?"Leave both fields blank to keep your saved Wi-Fi.":"Enter your WPA2 or WPA3 Personal network.");
  html.replace("@car",vehicle::enabled()?"checked":"");
  html.replace("@flip",rotated?"checked":"");
  html.replace("@swap",switchFav?"checked":"");
  for (int i=0;i<3;++i) html.replace("@l"+String(i),light==i?"selected":"");
  reply(200,html);
}
void save() {
  if (!local() || !token[0] || server.arg("token")!=token || submitted)
    return reply(403,"Reopen the setup page.");
  String name=server.arg("ssid"), pass=server.arg("pass"), url=server.arg("url"), level=server.arg("light");
  bool ts=server.hasArg("ts");
  String device=server.arg("device"), node=server.arg("node"), tls=server.arg("tls"), pem=server.arg("pem");
  if (hub::parseNumber(node.c_str())<2 || strlen(node.c_str())!=node.length()) return reply(400,"Invalid local node.");
  if (ts) {
    String ip=server.arg("ip"); ip.trim();
    if (!validHost(ip) || !isTailnet(ip.c_str())) return reply(400,"Enter the hub Tailscale IPv4 address.");
    url="https://"+ip+"/allscan/";
    if (!clean(device,1,32) || device.indexOf('.')>=0 || !validHost(device+".local"))
      return reply(400,"Use a device name with letters, digits and internal hyphens.");
  } else device="allstar-cyd";
  tls.trim(); pem.replace("\r",""); pem.trim();
  if (tls.length() && !validHost(tls)) return reply(400,"Invalid certificate name.");
  if (pem.length() && (pem.length()>2301 || !pem.startsWith("-----BEGIN CERTIFICATE-----") ||
      !pem.endsWith("-----END CERTIFICATE-----") || pem.indexOf("PRIVATE KEY")>=0))
    return reply(400,"Use a public certificate in PEM format.");
  url.trim();
  if (!url.endsWith("/")) url+="/";
  if (!url.startsWith("https://") || !url.endsWith("/allscan/") ||
      !validHost(url.substring(8,url.length()-9)))
    return reply(400,"Use https://hostname/allscan/ or https://IPv4/allscan/ without credentials. Go back to retry.");
  if (!(hasWifi && !name.length() && !pass.length()) &&
      (!clean(name,1,32) || !clean(pass,8,63)))
    return reply(400,"Enter a 1-32 byte SSID and an 8-63 byte password. Go back to retry.");
  if (level!="0" && level!="1" && level!="2") return reply(400,"Invalid brightness.");
  static Trial trial;
  explicit_bzero(&trial,sizeof trial);
  const String &keep=server.arg("keep");
  if (!server.hasArg("keep") || keep.length()>384 || keep.length()!=strlen(keep.c_str()) ||
      !hub::parseProtection(hub::parseNumber(node.c_str()),keep.c_str(),trial.keep))
    return reply(400,"Enter up to 32 different node numbers from 2 to 9999999. Omit the local hub and leading zeros.");
  if (trial.keep.removes(hub::protection) && !server.hasArg("removeKeep"))
    return reply(400,"Go back and confirm removal of previously protected nodes, or restore them to the list.");
  trial.site.tailscale=ts;
  device.toCharArray(trial.site.device,sizeof trial.site.device);
  node.toCharArray(trial.site.node,sizeof trial.site.node);
  tls.toCharArray(trial.site.tlsName,sizeof trial.site.tlsName);
  if (!server.hasArg("resetca")) {
    if (pem.length()) (pem+"\n").toCharArray(trial.site.certificate,sizeof trial.site.certificate);
    else if (!strcmp(site.host,url.substring(8,url.length()-9).c_str()) &&
             !strcmp(site.node,trial.site.node) && !strcmp(site.tlsName,trial.site.tlsName) &&
             site.tailscale==ts)
      strlcpy(trial.site.certificate,site.certificate,sizeof trial.site.certificate);
  }
  name.toCharArray(trial.wifi.name,sizeof trial.wifi.name);
  pass.toCharArray(trial.wifi.password,sizeof trial.wifi.password);
  url.substring(8,url.length()-9).toCharArray(trial.site.host,sizeof trial.site.host);
  const String &user=server.arg("asuser"), &password=server.arg("aspass");
  trial.replaceLogin=user.length() || password.length();
  if (trial.replaceLogin) {
    if (!clean(user,1,32) || !clean(password,1,63) ||
        strlen(user.c_str())!=user.length() || strlen(password.c_str())!=password.length()) {
      explicit_bzero(&trial,sizeof trial);
      return reply(400,"Enter both AllScan fields (username up to 32 bytes, password up to 63) or leave both blank.");
    }
    vehicle::Login login{};
    user.toCharArray(login.user,sizeof login.user);
    password.toCharArray(login.pass,sizeof login.pass);
    if (!vehicle::seal(login,trial.login,trial.site)) {
      explicit_bzero(&trial,sizeof trial);
      return reply(500,"Cannot protect AllScan login. Settings not saved.");
    }
  }
  trial.car=trial.replaceLogin || server.hasArg("car");
  trial.switching=server.hasArg("swap");
  trial.flip180=server.hasArg("flip180");
  trial.brightness=level.toInt();
  bool ok=prefs->putBytes("webTrial",&trial,sizeof trial)==sizeof trial;
  explicit_bzero(&trial,sizeof trial);
  if (!ok) return reply(500,"Could not stage settings. Check device storage.");
  reply(200,"<meta name=viewport content='width=device-width, initial-scale=1'><h2>Restarting AllStar-CYD</h2>Check the touchscreen. The previous Wi-Fi profile stays saved until the new connection succeeds.");
  submitted=millis();
}
}
bool isTailnet(const char *host) {
  IPAddress ip;
  return ip.fromString(host) && ip[0]==100 && ip[1]>=64 && ip[1]<=127;
}
bool take(Preferences &store, Trial &out) {
  if (!store.isKey("webTrial")) return false;
  bool ok=store.getBytesLength("webTrial")==sizeof out &&
    store.getBytes("webTrial",&out,sizeof out)==sizeof out;
  return store.remove("webTrial") && ok && !out.site.host[95] && validHost(out.site.host) &&
    !out.site.node[7] && out.keep.valid(hub::parseNumber(out.site.node)) && out.flip180<=1 && out.brightness<3 && !out.wifi.name[32] && !out.wifi.password[63] &&
    (!out.wifi.name[0] || strlen(out.wifi.password)>=8);
}
bool start(Preferences &store,Adafruit_ST7789 &lcd,bool saved,bool switching,uint8_t brightness,bool flipped) {
  prefs=&store; hasWifi=saved; switchFav=switching; light=brightness; rotated=flipped;
  if (!WiFi.mode(WIFI_AP) || !WiFi.setBandMode(WIFI_BAND_MODE_2G_ONLY)) return false;
  // Compatibility mode for setup only. Normal STA operation retains Wi-Fi 6.
  if (esp_wifi_set_protocol(WIFI_IF_AP,WIFI_PROTOCOL_11B|WIFI_PROTOCOL_11G|WIFI_PROTOCOL_11N)!=ESP_OK)
    Serial0.println("Setup using default protocols");
  // Per-boot numeric setup password, also encoded in the Wi-Fi QR.
  char key[10];
  snprintf(key,sizeof key,"%09u",unsigned(esp_random()%1000000000));
  char ssid[16];
  snprintf(ssid,sizeof ssid,"CYD-Setup-%04X",unsigned(ESP.getEfuseMac()&0xffff));
  for (int i=0;i<32;++i) token[i]="0123456789abcdef"[esp_random()&15];
  token[32]=0;
  if (!WiFi.softAP(ssid,key,1,0,1,false,WIFI_AUTH_WPA2_PSK,WIFI_CIPHER_TYPE_CCMP) ||
      !WiFi.softAPConfig(gateway,gateway,IPAddress(255,255,255,0))) return false;
  wifi_config_t actual{};
  bool matches=esp_wifi_get_config(WIFI_IF_AP,&actual)==ESP_OK &&
    actual.ap.authmode==WIFI_AUTH_WPA2_PSK &&
    !memcmp(actual.ap.ssid,ssid,strlen(ssid)+1) &&
    !memcmp(actual.ap.password,key,sizeof key) && WiFi.softAPIP()==gateway;
  explicit_bzero(&actual,sizeof actual);
  if (!matches) {
    Serial0.println("Setup AP mismatch");
    return false;
  }
  WiFi.onEvent(stationEvent);
  Serial0.println("Setup AP verified");
  server.on("/",HTTP_GET,form);
  server.on("/save",HTTP_POST,save);
  server.onNotFound([](){reply(404,"Open http://192.168.4.1/");});
  server.begin();
  opened=millis();
  // 41 bytes fit version 3-M. Keep a full four-module white border.
  constexpr int bytes=qrcodegen_BUFFER_LEN_FOR_VERSION(3);
  uint8_t scratch[bytes],matrix[bytes];
  char payload[90];
  snprintf(payload,sizeof payload,"WIFI:T:WPA;S:%s;P:%s;;",ssid,key);
  lcd.fillScreen(0x0864);
  lcd.setTextSize(1);
  lcd.setTextColor(0x67F9);
  lcd.setCursor(196,10);lcd.print("1  SCAN OR JOIN");
  lcd.setTextColor(ST77XX_WHITE);
  lcd.setCursor(196,30);lcd.print(ssid);
  lcd.setCursor(196,52);lcd.print("Password");
  lcd.setTextSize(2);
  lcd.setCursor(196,67);lcd.print(key);
  lcd.setTextSize(1);
  lcd.setCursor(196,98);lcd.print("Stay on Wi-Fi even");
  lcd.setCursor(196,110);lcd.print("without internet");
  lcd.setTextColor(0x67F9);
  lcd.setCursor(196,134);lcd.print("2  OPEN IN BROWSER");
  lcd.setTextColor(ST77XX_WHITE);
  lcd.setCursor(196,150);lcd.print("http://192.168.4.1");
  lcd.setCursor(196,175);lcd.print("10 minute timeout");
  if (qrcodegen_encodeText(payload,scratch,matrix,qrcodegen_Ecc_MEDIUM,3,3,qrcodegen_Mask_AUTO,true)) {
    int n=qrcodegen_getSize(matrix), s=190/(n+8), offset=(190-n*s)/2;
    lcd.fillRect(0,0,190,190,ST77XX_WHITE);
    for (int y=0;y<n;++y) for (int x=0;x<n;++x)
      if (qrcodegen_getModule(matrix,x,y)) lcd.fillRect(offset+x*s,offset+y*s,s,s,ST77XX_BLACK);
  }
  explicit_bzero(payload,sizeof payload);
  explicit_bzero(matrix,sizeof matrix); explicit_bzero(scratch,sizeof scratch);
  return true;
}
bool tick() {
  if (submitted) {
    if (millis()-submitted>=1200) ESP.restart();
  } else if (millis()-opened>=600000) return false;
  else server.handleClient();
  return true;
}
void stop() {
  server.stop();
  explicit_bzero(token,sizeof token);
  WiFi.softAPdisconnect(true);
}
}
