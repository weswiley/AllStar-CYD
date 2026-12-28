#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <Preferences.h>
#include <Adafruit_ST7789.h>
#include "calibration.h"
#include "vpn.h"
#include "tls_memory.h"
#include "setup_portal.h"
#include "hub.h"
#include "updates.h"
#include "trust.h"
#include "vehicle.h"
#include "esp_rom_crc.h"

constexpr int TOUCH_CS=1, SD_CS=10, TFT_CS=23, TFT_DC=24, TFT_BL=25;
#include "frame.h"
Adafruit_ST7789 display(&SPI,TFT_CS,TFT_DC,-1);
Frame frame;
Adafruit_GFX *surface=&display;
Adafruit_GFX &graphics() { return *surface; }
constexpr uint16_t bg=0x0864, panel=0x1948, teal=0x03AE, mint=0x67F9;
Preferences prefs;
bool storage, autoOpen=false;
bool flipped=false;
void orientDisplay(bool flip) {
  flipped=flip;
  display.setRotation(flipped?3:1);
}
uint8_t brightness=0;
constexpr uint8_t levels[]={255,130,45};
const char *brightnessName[]={"Day","Dim","Night"};
Calibration cal{};
int step;
enum Screen { UPDATES, SETTINGS_MENU, DISPLAY_MENU, WIFI_MENU, TAIL_MENU, WEB_CONFIRM, CERT_CONFIRM, WEB_SETUP, TAIL_QR, CAL, HOME, SCAN, LIST, KEYS, JOIN, FORGET, HUB, LOADING, CHOOSE, OPTIONS, DROP_GROUP, VEHICLE, ERASE_LOGIN, MANUAL, MANUAL_ACTION, MANUAL_CONFIRM };
Screen screen;
enum Entry { NETWORK, USERNAME, PASSWORD };
Entry entry=NETWORK;
char account[33]{}, secret[64]{};
uint32_t hubActivity;
void wipeLogin() {
  explicit_bzero(account,sizeof account);
  explicit_bzero(secret,sizeof secret);
  entry=NETWORK;
}
portal::Trial trialSettings{};
bool switching=true, webTrial=false,setupRequested=false;
Profile saved{}, candidate{};
bool testing=false, online=false;
uint32_t started, retryAt;
bool retryPending=false;
int networks, page, layout, typed;
const char *notice="";
constexpr char keyboard[][41]={
  "1234567890qwertyuiopasdfghjkl-zxcvbnm,./",
  "1234567890QWERTYUIOPASDFGHJKL_ZXCVBNM:?!",
  "12345678!@#$%^&*()-_=+[]{}\\|;:'\",.<>/?`~"
};
constexpr bool checkKeyboard() {
  bool seen[127]={};
  for (auto &plane:keyboard) {
    for (int i=0;i<40;++i) {
      unsigned key=plane[i];
      if (key<33 || key>126) return false;
      seen[key]=true;
    }
  }
  for (int i=33;i<=126;++i) if (!seen[i]) return false;
  return true;  // Space has a dedicated key.
}
static_assert(checkKeyboard(),"Missing keyboard character");

void label(int x,int y,const String &s,uint16_t color=ST77XX_WHITE,int size=2) {
  graphics().setTextColor(color);
  graphics().setTextSize(size);
  graphics().setCursor(x,y);
  graphics().print(s);
}
void button(int x,int y,int w,int h,const String &s,bool accent=false) {
  graphics().fillRoundRect(x+2,y+2,w-4,h-4,5,accent?teal:panel);
  int scale=int(s.length()*12)<=w-6?2:1;
  label(x+(w-int(s.length())*6*scale)/2,y+(h-8*scale)/2,s,ST77XX_WHITE,scale);
}
String visible(String s) {
  for (unsigned i=0;i<s.length();++i)
    if (s[i]<32 || s[i]>126) s.setCharAt(i,'?');
  return s;
}
void title(Screen next,const char *text) {
  screen=next;
  graphics().fillScreen(bg);
  label(8,10,text,mint);
}
int adc(uint8_t cmd) {
  SPI.transfer(cmd);
  return (SPI.transfer16(0)>>3)&4095;
}
bool readRaw(Point &p) {
  SPI.beginTransaction(SPISettings(1000000,MSBFIRST,SPI_MODE0));
  digitalWrite(TOUCH_CS,LOW);
  int a=adc(0xB1), b=adc(0xC1);
  adc(0xD1);
  p.x=adc(0xD1);
  p.y=adc(0x90);
  digitalWrite(TOUCH_CS,HIGH);
  SPI.endTransaction();
  return a>0 && a<4095 && a+4095-b>400 && p.x>0 && p.x<4095 && p.y>0 && p.y<4095;
}
// Emit one event per stable press and require a sustained release.
bool held=false;
uint32_t lastDown;
bool tap(Point &out) {
  static int n=0;
  static Point sum;
  Point p;
  if (!readRaw(p)) {
    n=0;
    if (millis()-lastDown>65) held=false;
    return false;
  }
  lastDown=millis();
  if (held) return false;
  if (!n || abs(p.x-sum.x/n)>100 || abs(p.y-sum.y/n)>100) {
    sum=p;
    n=1;
    return false;
  }
  sum.x+=p.x;
  sum.y+=p.y;
  if (++n<4) return false;
  out={sum.x/n,sum.y/n};
  held=true;
  n=0;
  return true;
}
void target(bool retry=false) {
  title(CAL,"");
  label(56,52,retry?"Retry calibration":"Touch calibration",mint);
  label(52,77,"Tap each crosshair");
  label(124,156,String(step+1)+" / 5");
  auto p=orientPoint(targets[step],flipped);
  graphics().drawCircle(p.x,p.y,15,mint);
  graphics().drawFastHLine(p.x-18,p.y,37,ST77XX_WHITE);
  graphics().drawFastVLine(p.x,p.y-18,37,ST77XX_WHITE);
}
const char *displayedVpn=nullptr;
void vpnRow() {
  displayedVpn=vpn::status();
  graphics().fillRect(0,96,320,44,bg);
  label(8,102,"Tailscale",mint);
  label(8,125,displayedVpn,ST77XX_WHITE,1);
  if (vpn::qrSize()) button(196,96,124,44,"Show QR",true);
}
bool qrHidden=false;
uint32_t qrShown=0;
void showTailQR() {
  screen=TAIL_QR;
  int n=vpn::qrSize(), scale=228/(n+8);
  int offset=(228-scale*n)/2;
  graphics().fillScreen(bg);
  graphics().fillRect(0,6,228,228,ST77XX_WHITE);
  qrShown=vpn::qrRevision();
  for(int y=0;y<n;++y) for(int x=0;x<n;++x) {
    bool dark=vpn::qrDark(x,y);
    if(dark) graphics().fillRect(offset+x*scale,6+offset+y*scale,scale,scale,ST77XX_BLACK);
  }
  label(234,42,"Scan",mint);
  label(234,66,"to join",mint);
  label(234,96,"Tailscale",ST77XX_WHITE,1);
  button(232,177,86,52,"Hide");
}
bool viewingLinks=false;
int linkPage=0;
void home() {
  viewingLinks=false;
  title(HOME,"AllStar-CYD 0.23.0");
  label(9,32,"Hub "+String(site.node));
  label(237,15,vehicle::enabled()?"Car ON":"Car OFF",mint,1);
  label(9,55,online?"Wi-Fi "+WiFi.localIP().toString():"Wi-Fi offline",online?mint:ST77XX_YELLOW);
  label(9,79,saved.name[0]?visible(saved.name):"No saved network",ST77XX_WHITE,1);
  vpnRow();
  label(9,145,storage?notice:"Storage unavailable - session only",ST77XX_YELLOW,1);
  button(0,166,160,74,"AllScan",true);
  button(160,166,160,74,"Settings");
}
void settingsMenu() {
  autoOpen=false;
  title(SETTINGS_MENU,"Settings");
  button(0,40,160,50,"Display",true);
  button(160,40,160,50,"Wi-Fi",true);
  button(0,90,160,50,"AllScan",true);
  button(160,90,160,50,"Tailscale",true);
  button(0,140,160,50,"Web setup");
  button(160,140,160,50,"Updates",true);
  button(0,190,320,50,"Home");
}
updates::State shownUpdate=updates::Idle;
uint32_t updateShownAt=0;
void updateMenu() {
  using namespace updates;
  title(UPDATES,"Firmware updates");
  shownUpdate=state();
  updateShownAt=millis();
  label(8,40,String("Installed  ")+current);
  label(8,68,"GitHub / weswiley/AllStar-CYD",mint,1);
  if (shownUpdate==Checking || shownUpdate==Installing || shownUpdate==Restart) {
    label(8,100,shownUpdate==Checking?"Checking GitHub...":
          shownUpdate==Restart?"Restarting...":"Installing...",mint);
    label(8,145,"Keep power connected",ST77XX_YELLOW);
    return;
  }
  if (shownUpdate==Available) {
    label(8,95,String("Available  ")+version(),mint);
    label(8,127,"Installs and restarts. Keep power connected.",ST77XX_YELLOW,1);
  } else if (shownUpdate==Current) label(8,95,"Up to date",mint);
  else if (shownUpdate==Failed) label(8,95,detail(),ST77XX_YELLOW,1);
  else label(8,95,"Check for a new release");
  button(0,174,136,66,"Back");
  button(136,174,184,66,shownUpdate==Available?"Install":"Check",true);
}
void updateTick() {
  using namespace updates;
  if (shownUpdate!=state()) return updateMenu();
  if (shownUpdate==Restart && millis()-updateShownAt>=1200) ESP.restart();
  if (shownUpdate!=Installing) return;
  static int last=-1, lastRetry=-1;
  int value=progress(), attempt=updates::retry();
  if (last==value && attempt==lastRetry && millis()-updateShownAt>100) return;
  lastRetry=attempt;
  if (attempt) {
    graphics().fillRect(8,122,302,15,bg);
    label(8,125,"Download retry "+String(attempt)+" of 3",ST77XX_YELLOW,1);
  }
  last=value;
  graphics().fillRect(8,185,304,32,bg);
  graphics().fillRect(8,185,240,20,panel);
  graphics().fillRect(8,185,240*value/100,20,teal);
  label(254,188,String(value)+"%");
}
void displayMenu() {
  title(DISPLAY_MENU,"Display");
  button(0,40,320,50,String("Brightness: ")+brightnessName[brightness],true);
  button(0,90,320,50,flipped?"Rotate: 180 deg":"Rotate: 0 deg",true);
  button(0,140,320,50,"Calibrate touch");
  button(0,190,320,50,"Back");
}
void wifiMenu() {
  title(WIFI_MENU,"Wi-Fi");
  label(9,42,saved.name[0]?visible(saved.name):"No saved network",mint,1);
  label(9,60,WiFi.status()==WL_CONNECTED?WiFi.localIP().toString():"Offline",ST77XX_WHITE,1);
  button(0,78,320,54,"Choose Wi-Fi",true);
  button(0,132,320,54,saved.name[0]?"Forget network":"No saved network");
  button(0,186,320,54,"Back");
}
void tailMenu() {
  title(TAIL_MENU,"Tailscale");
  displayedVpn=vpn::status();
  label(9,40,displayedVpn,mint,1);
  label(9,58,vpn::enabled()?site.host:"Direct HTTPS",ST77XX_WHITE,1);
  button(0,78,320,54,vpn::qrSize()?"Show approval QR":"No pending approval",vpn::qrSize());
  button(0,132,320,54,"Configure",true);
  button(0,186,320,54,"Back");
}
void confirmSetup() {
  title(WEB_CONFIRM,"Open web setup?");
  label(10,62,"Restarts the controller");
  label(10,90,"and pauses Wi-Fi.");
  label(10,124,"Keep settings with Cancel.",mint,1);
  button(0,174,160,66,"Cancel");
  button(160,174,160,66,"Restart",true);
}
void vehicleMenu() {
  title(VEHICLE,"AllScan settings");
  label(9,35,vehicle::hasLogin()?"Web login saved":vehicle::saved()?"Session only - no saved password":"No saved login",mint,1);
  button(0,48,320,48,vehicle::enabled()?"Vehicle Mode ON":"Vehicle Mode OFF",vehicle::enabled());
  button(0,96,320,48,switching?"Switch favorites ON":"Switch favorites OFF",switching);
  button(0,144,320,48,"Forget AllScan login");
  button(0,192,320,48,"Back");
}
void join(bool trial) {
  testing=trial;
  retryPending=false;
  online=false;
  const Profile &p=trial?candidate:saved;
  title(JOIN,"Joining Wi-Fi");
  label(10,80,visible(p.name),ST77XX_WHITE,1);
  label(10,118,"Waiting for IP...");
  button(0,195,320,45,"Cancel");
  WiFi.disconnect(false,false,300);
  WiFi.begin(p.name,p.password);
  started=millis();
}
void startStation() {
  if (!WiFi.mode(WIFI_STA) || !WiFi.setBandMode(WIFI_BAND_MODE_AUTO))
    notice="Radio initialization failed";
  WiFi.setAutoReconnect(false);
  // USB-powered controller: avoid waiting for modem wakeups on short polls.
  Serial0.println(WiFi.setSleep(false)?"Wi-Fi power save off":"Wi-Fi sleep unchanged");
}
void resume() {
  if (setupRequested) {
    setupRequested=false;
    if (portal::start(prefs,graphics(),saved.name[0],switching,brightness,flipped)) {
      screen=WEB_SETUP;
      return button(0,194,320,46,"Cancel");
    }
    portal::stop();
    startStation();
    notice="Web setup failed";
  }
  if (webTrial) {
    candidate=trialSettings.wifi.name[0]?trialSettings.wifi:saved;
    return join(true);
  }
  if (saved.name[0] && !online) join(false);
  else home();
}
bool supported(int i) {
  auto auth=WiFi.encryptionType(i);
  return auth==WIFI_AUTH_WPA2_PSK || auth==WIFI_AUTH_WPA3_PSK ||
         auth==WIFI_AUTH_WPA2_WPA3_PSK || auth==WIFI_AUTH_WPA_WPA2_PSK;
}
void list() {
  title(LIST,"Wi-Fi");
  label(86,14,"WPA2/3 Personal",mint,1);
  button(240,0,80,36,"Back");
  if (networks<=0) label(10,90,networks<0?"Scan failed":"No networks");
  for (int j=0;j<4 && page+j<networks;++j) {
    int i=page+j, y=36+j*40;
    graphics().fillRoundRect(2,y+1,316,38,4,panel);
    label(10,y+6,visible(WiFi.SSID(i)),ST77XX_WHITE,1);
    String info=WiFi.channel(i)>14?"5 GHz   ":"2.4 GHz ";
    info+=String(WiFi.RSSI(i))+" dBm    ";
    info+=supported(i)?"Select":"Unsupported";
    label(10,y+22,info,supported(i)?mint:ST77XX_YELLOW,1);
  }
  button(0,196,100,44,"Prev");
  button(100,196,120,44,"Rescan",true);
  button(220,196,100,44,"Next");
}
void scan() {
  title(SCAN,"Scanning both bands...");
  WiFi.scanDelete();
  page=0;
  networks=WiFi.scanNetworks(true);
  if (networks!=WIFI_SCAN_RUNNING) list();
}
bool polling=false, deferred=false;
Point deferredTap{};
hub::Snapshot pollView{};
uint32_t deferredAt=0;
uint32_t lastPoll;
int selected, favPage=0;
char digits[8]{};
hub::Action manualAction;
// Five equal-height rows: number strip, then a telephone keypad.
constexpr int padEdge(int col) { return col*320/3; }
constexpr int padKey(int x,int y) {
  if (x<0 || x>=320 || y<48 || y>=240) return -1;
  return (y/48-1)*3+(x<padEdge(1)?0:x<padEdge(2)?1:2);
}
constexpr bool checkPad() {
  for (int i=0;i<12;++i) {
    int col=i%3, top=48*(1+i/3);
    if (padKey(padEdge(col),top)!=i || padKey(padEdge(col+1)-1,top+47)!=i) return false;
  }
  return padKey(160,216)==10 && padKey(319,47)==-1 && padKey(320,239)==-1;
}
static_assert(checkPad());
void manualNumber() {
  hubActivity=millis();
  unsigned node=hub::parseNumber(digits);
  bool locked=hub::protectedNode(node);
  graphics().fillRect(80,0,160,48,bg);
  const char *value=*digits?digits:"Node #";
  label(160-9*strlen(value),locked?3:12,value,locked?ST77XX_YELLOW:mint,3);
  if (locked) label(106,32,"Node protected",ST77XX_YELLOW,1);
  button(padEdge(2),192,320-padEdge(2),48,polling?"Wait":"Next",!polling && hub::allowed(node));
}
void manualPad() {
  screen=MANUAL;
  graphics().fillScreen(bg);
  button(0,0,80,48,"Back");
  button(240,0,80,48,"Clear");
  for (int i=0;i<11;++i) {
    int col=i%3,x=padEdge(col),w=padEdge(col+1)-x,y=(i/3+1)*48;
    if (i==9) { button(x,y,w,48,"Delete"); continue; }
    graphics().fillRoundRect(x+2,y+2,w-4,44,6,panel);
    label(x+(w-24)/2,y+8,String(i==10?0:i+1),ST77XX_WHITE,4);
  }
  manualNumber();
}
void manualActions() {
  hubActivity=millis();
  title(MANUAL_ACTION,"Remote node");
  label(10,42,digits,mint,4);
  button(0,88,160,86,"Connect",true);
  button(160,88,160,86,"Disconnect");
  button(0,174,320,66,"Edit number");
}
void loading() {
  autoOpen=false;
  title(LOADING,"AllScan");
  label(10,90,"Checking hub...",mint);
  label(10,132,"Protected nodes skipped",ST77XX_WHITE,1);
}
void openDashboard() {
  if (!configured()) { notice="Use Web setup first"; return home(); }
  if (!online || !vpn::ready()) {
    notice=online?"":"Connect Wi-Fi first";
    autoOpen=online || vehicle::enabled();
    return home();
  }
  notice="";
  if (vehicle::enabled() && !hub::view().signedIn) hub::resumeVehicle();
  else hub::refresh();
  loading();
}
void centered(int x,int y,int w,const String &s,uint16_t color,int scale) {
  label(x+(w-int(s.length())*6*scale)/2,y,s,color,scale);
}
// The classic GFX glyph has five ink columns. Keep both rows at 3x
// height and narrow only the horizontal spacing for longer call signs.
constexpr int tileScale(int n) { return n<=8?3:2; }
constexpr int tilePitch(int n) { return n<=8?18:n<=12?12:11; }
constexpr int tileWidth(int n) { return (n-1)*tilePitch(n)+5*tileScale(n); }
static_assert(tileWidth(8)<=154 && tileWidth(12)<=154 && tileWidth(14)<=154);
void tileLine(int x,int y,const String &text,uint16_t color) {
  const int n=text.length();
  int left=x+(160-tileWidth(n))/2;
  for (int k=0;k<n;++k)
    graphics().drawChar(left+k*tilePitch(n),y,text[k],color,color,tileScale(n),3);
}
void linkedNodes(const hub::Snapshot &v,bool automatic) {
  static hub::Link previous[4]{};
  static int oldPage=-1, oldCount=-1;
  int pages=hub::linkPages(v.count);
  if (linkPage>=pages) linkPage=pages-1;
  hub::Link rows[4]{};
  if (v.links) for (int i=0;i<4 && linkPage*4+i<v.count;++i)
    rows[i]=v.links[linkPage*4+i];
  if (automatic && v.count>=0 && oldCount==v.count && oldPage==linkPage &&
      !memcmp(rows,previous,sizeof rows)) return;
  oldPage=linkPage;
  oldCount=v.count;
  memcpy(previous,rows,sizeof rows);
  graphics().fillScreen(bg);
  label(6,8,v.count<0?String("Offline"):"Links "+String(v.count),mint);
  label(132,11,site.node,ST77XX_WHITE,1);
  centered(202,8,94,String(linkPage+1)+"/"+String(pages),ST77XX_WHITE,2);
  if (v.count<0) centered(0,102,320,v.status?v.status:"No data",ST77XX_YELLOW,1);
  else if (!v.count) centered(0,102,320,"No connected nodes",mint,2);
  else if (!v.links) centered(0,102,320,"List unavailable",ST77XX_YELLOW,2);
  else for (int i=0;i<4 && rows[i].node[0];++i) {
    const auto &row=rows[i];
    int y=34+40*i;
    bool spoke=hub::protectedNode(hub::parseNumber(row.node));
    graphics().fillRoundRect(3,y,314,38,5,spoke?0x124B:panel);
    String number=visible(row.node);
    int scale=number.length()<=7?3:number.length()<=11?2:1;
    label(9,y+(38-scale*8)/2,number,ST77XX_WHITE,scale);
    label(144,y+5,row.call[0]?visible(row.call):String("-"),mint);
    String state=row.mode=='R'?"Monitor":row.mode=='C'?"Connecting":"Linked";
    if (spoke) state="Protected / "+state;
    label(144,y+25,state,spoke?ST77XX_YELLOW:ST77XX_WHITE,1);
  }
  button(0,196,60,44,"<",linkPage>0);
  button(60,196,96,44,"Back",true);
  button(156,196,104,44,"Refresh");
  button(260,196,60,44,">",linkPage+1<pages);
}
uint32_t promptAt;
void hubScreen(bool automatic=false,unsigned highlight=0,const char *message=nullptr) {
  if (const char *fingerprint=(polling || hub::busy())?nullptr:trust::pending()) {
    deferred=false;
    autoOpen=false;
    wipeLogin();
    hub::clear();
    title(CERT_CONFIRM,trust::changed()?"Certificate changed":"Trust AllScan?");
    label(8,34,String(site.host).substring(0,50),mint,1);
    label(8,44,String(site.host).substring(50),mint,1);
    label(8,58,"Compare SHA-256 with your server",ST77XX_WHITE,1);
    for (int row=0;row<4;++row) {
      String line;
      for (int col=0;col<16;++col) {
        if (col && !(col%4)) line+=" ";
        line+=fingerprint[row*16+col];
      }
      label(22,74+row*20,line,mint);
    }
    label(8,160,trust::changed()?"Replacing clears saved login":"Only trust if all digits match",ST77XX_YELLOW,1);
    button(0,182,156,58,"Cancel");
    button(160,182,160,58,trust::changed()?"Replace":"Trust",true);
    promptAt=millis();
    return;
  }
  const auto &v=polling?pollView:hub::view();
  static hub::Snapshot previous{};
  lastPoll=millis();
  if (!automatic) hubActivity=lastPoll;
  if (viewingLinks) { screen=HUB; return linkedNodes(v,automatic); }
  // Automatic updates stay on the same page. Only repaint changed regions.
  bool keepGrid=automatic && previous.active==v.active &&
    (previous.count>=0)==(v.count>=0) &&
    !memcmp(previous.modes,v.modes,sizeof v.modes) &&
    !memcmp(&previous.favorites,&v.favorites,sizeof v.favorites);
  bool keepButtons=automatic && previous.count==v.count &&
    previous.signedIn==v.signedIn && previous.reconnecting==v.reconnecting &&
    previous.favorites.size==v.favorites.size;
  bool same=keepGrid && keepButtons && previous.status==v.status &&
    previous.spokes==v.spokes && previous.rx==v.rx && previous.tx==v.tx;
  previous=v;
  if (same) return;
  screen=HUB;
  graphics().fillRect(0,0,320,52,bg);
  label(6,4,site.node,mint);
  bool valid=v.count>=0;
  const char *state=!valid?"OFFLINE":v.rx&&v.tx?"RX/TX":v.tx?"TX":v.rx?"RX":v.active?"LINKED":"IDLE";
  centered(95,4,113,state,v.tx?ST77XX_RED:v.rx?ST77XX_YELLOW:mint,2);
  label(222,8,v.reconnecting?"RETRYING":v.signedIn?"SIGNED IN":"GUEST",ST77XX_WHITE,1);
  String spokes="Protected links: ";
  spokes+=valid?String(__builtin_popcount(v.spokes)):String("?");
  label(6,26,spokes,mint,1);
  label(213,26,switching?"Switch ON":"Switch OFF",ST77XX_WHITE,1);
  label(6,39,message?message:(v.status?v.status:"No data"),ST77XX_YELLOW,1);
  int pages=max(1,(v.favorites.size+3)/4);
  if (favPage>=pages) favPage=0;
  if (!keepGrid) for (int i=0;i<4;++i) {
    int j=favPage*4+i, x=(i%2)*160, y=52+i/2*52;
    graphics().fillRect(x,y,160,52,bg);
    if (j>=v.favorites.size) continue;
    const auto &c=v.favorites.rows[j];
    bool active=v.active&(1u<<j);
    char mode=v.modes[j];
    bool locked=hub::protectedNode(c.node);
    bool yellow=(highlight&(1u<<j)) || (active && mode=='C');
    uint16_t fill=locked?0x39C7:yellow?ST77XX_YELLOW:!active?panel:mode=='R'?0x21AE:0x0344;
    graphics().fillRoundRect(x+2,y+1,156,50,5,fill);
    String call=visible(c.call);
    bool hasCall=call.length() && call!="-";
    tileLine(x,y+(hasCall?3:15),String(c.node),yellow?bg:ST77XX_WHITE);
    if (hasCall) tileLine(x,y+27,call,yellow?bg:locked?ST77XX_YELLOW:mint);
  }
  if (valid && !v.favorites.size) centered(0,86,320,"No favorites",mint,2);
  if (keepButtons) return;
  // Clear gaps and rounded corners left by the previous screen.
  graphics().fillRect(0,156,320,84,bg);
  if (message) return;
  button(0,156,64,40,"<",favPage>0);
  button(64,156,124,40,"Manual",true);
  button(188,156,68,40,String(favPage+1)+"/"+String(pages));
  button(256,156,64,40,">",favPage+1<pages);
  button(0,196,106,44,"Settings");
  button(106,196,108,44,valid?"Links "+String(v.count):String("Links ?"),true);
  button(214,196,106,44,v.reconnecting?"Retry":v.signedIn?"Options":"Sign in",true);
}
void options() {
  title(OPTIONS,"Favorite settings");
  button(0,36,320,40,switching?"Switch favorites: ON":"Switch favorites: OFF",switching);
  button(0,76,320,40,"Disconnect favorites");
  button(0,116,320,40,vehicle::saved()?"Forget AllScan login":"Clear login");
  button(0,156,320,40,"Back");
  label(12,210,"Protected nodes skipped",mint);
}
void choose(int i) {
  selected=i;
  const auto &v=polling?pollView:hub::view();
  bool linked=v.active&(1u<<i);
  hubScreen(false,1u<<i,linked?"Selected link - disconnect?":
    switching?"Switch favorites - protected nodes skipped":"Keep other favorites connected");
  screen=CHOOSE;
  if (polling) button(0,156,320,42,"Checking links...");
  else if (linked) button(0,156,320,42,"Disconnect");
  else {
    button(0,156,160,42,"Connect",true);
    button(160,156,160,42,"Monitor");
  }
  button(0,198,320,42,"Cancel");
  if (!polling) hub::prepareControl();
}
bool showedAcceptance=false;
void showCommand(unsigned mask,const char *action) {
  showedAcceptance=false;
  // Render from the last published snapshot before starting the worker.
  // LOADING ignores additional taps without replacing the grid.
  hubScreen(false,mask,action);
  centered(0,170,320,action,mint,2);
  centered(0,208,320,"Protected nodes skipped",ST77XX_WHITE,1);
  screen=LOADING;
}
void keys();
void signIn() {
  wipeLogin();
  entry=USERNAME;
  layout=typed=0;
  hubActivity=millis();
  keys();
}
int maximum() { return entry==USERNAME?32:63; }
int minimum() { return entry==NETWORK?8:entry==USERNAME?2:1; }
const char *action() { return entry==NETWORK?"Join":entry==USERNAME?"Next":"Login"; }
char *inputBuffer() { return entry==NETWORK?candidate.password:entry==USERNAME?account:secret; }
void mask() {
  graphics().fillRect(0,19,320,23,bg);
  if (entry==USERNAME) {
    label(9,24,account,mint,1);
    return;
  }
  label(9,22,String(typed)+" / 63",mint);
  for (int i=0;i<typed;++i) graphics().drawFastVLine(111+i*3,25,9,mint);
}
void keys() {
  title(KEYS,"");
  if (entry==NETWORK) {
    label(8,5,visible(candidate.name),ST77XX_WHITE,1);
    label(224,5,"Password 8-63",mint,1);
  } else label(8,5,entry==USERNAME?"AllScan username":"AllScan password",mint,1);
  mask();
  for (int i=0;i<40;++i)
    button(i%10*32,42+i/10*38,32,38,String(keyboard[layout][i]));
  button(0,194,52,46,"Back");
  button(52,194,62,46,layout==0?"ABC":layout==1?"#+=":"abc");
  button(114,194,76,46,"Space");
  button(190,194,54,46,"Del");
  button(244,194,76,46,action(),typed>=minimum());
}

void press(Point p) {
  if (screen==CAL) {
    cal.samples[step++]=p;
    if (step<5) return target();
    step=0;
    if (!cal.valid()) return target(true);
    if (!storage || prefs.putBytes("touch",&cal,sizeof cal)!=sizeof cal)
      notice="Calibration not saved";
    return resume();
  }
  Point xy;
  if (!cal.mapDisplay(p,xy,flipped)) return;
  int x=xy.x, y=xy.y;
  switch (screen) {
    case CERT_CONFIRM:
      if (y<182 || millis()-promptAt<1000) return;
      if (x<160) {
        trust::decline();
        notice="Trust declined - restart to retry";
        return home();
      }
      if (!storage || !trust::accept(prefs)) {
        trust::decline();
        notice="Check connection and Web setup";
        return home();
      }
      return openDashboard();
    case LOADING: break;
    case TAIL_QR:
      if (x>=232 && y>=177) { qrHidden=true; home(); }
      return;
    case SETTINGS_MENU:
      if (y<40) return;
      if (y<90) return x<160?displayMenu():wifiMenu();
      if (y<140) return x<160?vehicleMenu():tailMenu();
      if (y<190) return x<160?confirmSetup():updateMenu();
      return home();
    case UPDATES:
      if (y<174 || shownUpdate!=updates::state() || shownUpdate==updates::Checking ||
          shownUpdate==updates::Installing || shownUpdate==updates::Restart) return;
      if (x<136) return settingsMenu();
      if (shownUpdate==updates::Available && millis()-updateShownAt<1000) return;
      if (!hub::busy()) updates::start(shownUpdate==updates::Available);
      return updateMenu();
    case DISPLAY_MENU:
      if (y<40) return;
      if (y<90) {
        uint8_t next=(brightness+1)%3;
        if (!storage || !prefs.putUChar("brightness",next)) {
          notice="Brightness not saved";
          return home();
        }
        brightness=next;
        analogWrite(TFT_BL,levels[brightness]);
        return displayMenu();
      }
      if (y<140) {
        if (!storage || !prefs.putBool("flip180",!flipped)) {
          notice="Rotation not saved";
          return home();
        }
        orientDisplay(!flipped);
        return displayMenu();
      }
      if (y<190) { step=0; return target(); }
      return settingsMenu();
    case WIFI_MENU:
      if (y<78) return;
      if (y<132) { entry=NETWORK; return scan(); }
      if (y>=186) return settingsMenu();
      if (!saved.name[0]) return;
      title(FORGET,"Forget this network?");
      label(8,85,visible(saved.name),ST77XX_WHITE,1);
      button(0,180,160,60,"Cancel");
      button(160,180,160,60,"Forget",true);
      return;
    case TAIL_MENU:
      if (y<78) return;
      if (y<132) {
        if (vpn::qrSize()) { qrHidden=false; showTailQR(); }
        return;
      }
      if (y<186) return confirmSetup();
      return settingsMenu();
    case WEB_CONFIRM:
      if (y<174) return;
      if (x<160) return settingsMenu();
      if (storage && prefs.putBool("webOnce",true)) ESP.restart();
      notice="Cannot start web setup";
      return home();
    case VEHICLE:
      if (y<48) return;
      if (y<96) {
        if (!vehicle::enable(!vehicle::enabled())) {
          notice="Vehicle setting not saved";
          return home();
        }
        hub::clear();
        return vehicleMenu();
      }
      if (y<144) {
        if (!storage || !prefs.putBool("switchFav",!switching)) {
          notice="Switch setting not saved";
          return home();
        }
        switching=!switching;
        return vehicleMenu();
      }
      if (y>=192) return settingsMenu();
      title(ERASE_LOGIN,"Forget saved login?");
      label(8,60,"Disables Vehicle Mode");
      label(8,92,"Wi-Fi and VPN unchanged",mint);
      button(0,158,160,64,"Cancel");
      button(160,158,160,64,"Forget");
      break;
    case ERASE_LOGIN:
      if (y<158 || y>=222) break;
      if (x<160) return vehicleMenu();
      hub::clear();
      notice=vehicle::forget()?"Login removed":"Removal incomplete";
      return home();
    case HUB: {
      // Local navigation can use the immutable pre-poll view. The worker
      // writes to the opposite link bank. Never defer a command button.
      if (polling) {
        bool canSelect=pollView.count>=0 && pollView.signedIn && !viewingLinks &&
          ((y>=52 && y<156) || (y>=156 && y<196 && x>=64 && x<188));
        const bool local=canSelect || (viewingLinks ? y>=196 && (x<156 || x>=260) :
          (y>=156 && y<196 && (x<64 || x>=256)) || (y>=196 && x>=106 && x<214));
        if (!local) {
          if (!deferred) {
            deferredTap=p; deferred=true; deferredAt=millis();
            graphics().fillCircle(309,10,5,ST77XX_YELLOW);
          }
          break;
        }
        deferred=false;
      } else if (hub::busy()) break;
      hubActivity=millis();
      const auto &v=polling?pollView:hub::view();
      if (viewingLinks) {
        if (y<196) break;
        if (x<60) { if (linkPage>0) --linkPage; }
        else if (x<156) { viewingLinks=false; graphics().fillRect(0,156,320,84,bg); }
        else if (x<260) { hub::refresh(); return loading(); }
        else if (linkPage+1<hub::linkPages(v.count)) ++linkPage;
        return hubScreen();
      }
      if (y>=196) {
        if (x<106) return settingsMenu();
        if (x<214) { viewingLinks=true; linkPage=0; return hubScreen(); }
        if (v.reconnecting) { hub::refresh(); return loading(); }
        if (v.signedIn) return options();
        return signIn();
      }
      if (y<52 || v.count<0) break;
      if (y>=156) {
        if (x<64) { if (favPage>0) --favPage; return hubScreen(); }
        if (x>=256) { if ((favPage+1)*4<v.favorites.size) ++favPage; return hubScreen(); }
        if (x>=188) break;
        if (!v.signedIn) return signIn();
        digits[0]=0;
        return manualPad();
      }
      int index=favPage*4+(y-52)/52*2+x/160;
      if (index>=v.favorites.size || !hub::allowed(v.favorites.rows[index].node)) break;
      if (!v.signedIn) return signIn();
      return choose(index);
    }
    case MANUAL: {
      if (y<48) {
        if (x<80) return hubScreen();
        if (x>=240) { digits[0]=0; manualNumber(); }
        break;
      }
      int key=padKey(x,y);
      if (key<0) break;
      if (key==11) {
        if (!polling && hub::allowed(hub::parseNumber(digits))) manualActions();
        break;
      }
      int len=strlen(digits);
      if (key==9) { if (len) digits[len-1]=0; }
      else if (len<7 && (len || key!=10)) {
        digits[len]=key==10?'0':char('1'+key);
        digits[len+1]=0;
      }
      return manualNumber();
    }
    case MANUAL_ACTION: {
      if (y>=174) return manualPad();
      if (y<88 || !hub::allowed(hub::parseNumber(digits))) break;
      hubActivity=millis();
      manualAction=x<160?hub::Action::Connect:hub::Action::Drop;
      hub::prepareControl();
      title(MANUAL_CONFIRM,x<160?"Connect to hub?":"Disconnect from hub?");
      label(10,48,digits,mint,4);
      label(10,98,"Only this node changes");
      label(10,127,"Protected nodes skipped",mint);
      button(0,165,160,66,"Cancel");
      button(160,165,160,66,"Confirm",true);
      break;
    }
    case MANUAL_CONFIRM:
      if (polling) break;
      if (y<165 || y>=231) break;
      if (x<160) return manualPad();
      showCommand(0,manualAction==hub::Action::Drop?"Disconnecting...":"Connecting...");
      hub::manual(hub::parseNumber(digits),manualAction);
      return;
    case CHOOSE:
      if (y>=198) return hubScreen();
      if (polling) break;
      if (y>=156) {
        auto cmd=(hub::view().active&(1u<<selected))?hub::Action::Drop:
                 x<160?hub::Action::Connect:hub::Action::Monitor;
        showCommand(1u<<selected,cmd==hub::Action::Drop?"Disconnecting...":
                    cmd==hub::Action::Monitor?"Monitoring...":"Connecting...");
        hub::control(selected,cmd,switching);
        return;
      }
      break;
    case OPTIONS:
      hubActivity=millis();
      if (y<36) break;
      if (y<76) {
        switching=!switching;
        if (storage) prefs.putBool("switchFav",switching);
        return options();
      }
      if (y<116) {
        if (!hub::view().active) return hubScreen();
        hub::prepareControl();
        title(DROP_GROUP,"Disconnect favorites?");
        label(8,64,"Only linked favorites");
        label(8,94,"Protected nodes skipped",mint);
        button(0,156,160,72,"Cancel");
        button(160,156,160,72,"Confirm");
        break;
      }
      if (y<156) {
        hub::clear();
        if (vehicle::saved()) return vehicleMenu();
        hub::refresh();
        return loading();
      }
      return hubScreen();
    case DROP_GROUP:
      if (y<156 || y>=228) break;
      if (x<160) return hubScreen();
      showCommand(hub::view().active,"Disconnecting...");
      hub::control(-1,hub::Action::DropFavorites,false);
      return;
    case HOME:
      if (vpn::qrSize() && y>=96 && y<140) { qrHidden=false; return showTailQR(); }
      if (y>=166) return x<160?openDashboard():settingsMenu();
      return;
    case FORGET:
      if (y<180) break;
      if (x<160) return wifiMenu();
      {
        if (storage && prefs.isKey("wifi") && !prefs.remove("wifi")) {
          notice="Could not remove profile";
        } else {
          hub::clear();
          vpn::tick(false);
          WiFi.disconnect(false,true,500);
          online=false;
          saved={};
          retryPending=false;
          notice="Profile removed";
        }
      }
      home();
      break;
    case LIST:
      if (y<36) {
        if (x>=240) {
          WiFi.scanDelete();
          wifiMenu();
        }
      } else if (y>=196) {
        if (x<100 && page>=4) { page-=4; list(); }
        else if (x>=220 && page+4<networks) { page+=4; list(); }
        else if (x>=100 && x<220) scan();
      } else {
        int i=page+(y-36)/40;
        if (i>=networks || !supported(i)) break;
        String ssid=WiFi.SSID(i);
        if (!ssid.length()) break;
        candidate={};
        ssid.toCharArray(candidate.name,sizeof candidate.name);
        layout=typed=0;
        keys();
      }
      break;
    case KEYS: {
      hubActivity=millis();
      char *buffer=inputBuffer();
      char key=0;
      if (y<42) break;
      if (y<194) key=keyboard[layout][(y-42)/38*10+x/32];
      else if (x<52) {
        if (entry!=NETWORK) { wipeLogin(); return hubScreen(); }
        candidate={};
        return list();
      }
      else if (x<114) { layout=(layout+1)%3; return keys(); }
      else if (x<190) key=' ';
      else if (x<244) {
        if (typed) buffer[--typed]=0;
      } else if (typed>=minimum()) {
        if (entry==USERNAME) {
          typed=layout=0;
          entry=PASSWORD;
          return keys();
        }
        if (entry==PASSWORD) {
          hub::login(account,secret);
          wipeLogin();
          return loading();
        }
        WiFi.scanDelete();
        hub::clear();
        vpn::tick(false);
        online=false;
        return join(true);
      }
      if (key && typed<maximum()) buffer[typed++]=key;
      mask();
      button(244,194,76,46,action(),typed>=minimum());
      break;
    }
    case JOIN:
      if (y>=195) {
        WiFi.disconnect(false,false,500);
        webTrial=false;
        explicit_bzero(&trialSettings,sizeof trialSettings);
        candidate={};
        notice="Canceled";
        home();
      }
      break;
    default: break;
  }
}

void tick() {
  // Poll asynchronously so touch input remains responsive during joins.
  if (screen==SCAN) {
    networks=WiFi.scanComplete();
    if (networks!=WIFI_SCAN_RUNNING) list();
  } else if (screen==JOIN) {
    if (WiFi.status()==WL_CONNECTED && WiFi.SSID()==(testing?candidate.name:saved.name) &&
        WiFi.localIP()!=IPAddress(0,0,0,0)) {
      online=true;
      autoOpen=vehicle::enabled();
      if (webTrial) {
        webTrial=false;
        bool ok=storage && (!trialSettings.wifi.name[0] ||
          prefs.putBytes("wifi",&candidate,sizeof candidate)==sizeof candidate);
        if (ok) saved=candidate;
        candidate={};
        vehicle::Login login{};
        bool change=trialSettings.replaceLogin;
        ok=ok && (!change || vehicle::unlock(login,trialSettings.login,trialSettings.site)) &&
          vpn::configure(trialSettings.site) && (!change || vehicle::replace(login)) &&
          vehicle::enable(trialSettings.car) && prefs.putBool("switchFav",trialSettings.switching) &&
          prefs.putUChar("brightness",trialSettings.brightness) &&
          prefs.putBool("flip180",trialSettings.flip180) &&
          prefs.putBytes("keepNodes",&trialSettings.keep,sizeof trialSettings.keep)==sizeof trialSettings.keep;
        if (ok) hub::protection=trialSettings.keep;
        else hub::protection={};
        if (ok) {
          orientDisplay(trialSettings.flip180);
          brightness=trialSettings.brightness;
          analogWrite(TFT_BL,levels[brightness]);
          switching=trialSettings.switching;
        }
        autoOpen=ok;
        notice=ok?"Web settings saved":"Check settings - write failed";
        explicit_bzero(&trialSettings,sizeof trialSettings);
      } else if (testing) {
        saved=candidate;
        candidate={};
        notice=storage && prefs.putBytes("wifi",&saved,sizeof saved)==sizeof saved
          ?"Network saved":"Session only - save failed";
      } else notice="Connected";
      home();
    } else if (millis()-started>=20000) {
      WiFi.disconnect(false,false,500);
      webTrial=false;
      explicit_bzero(&trialSettings,sizeof trialSettings);
      candidate={};
      notice=testing?"Join failed - profile unchanged":"Offline - retry in 30 seconds";
      retryPending=!testing;
      retryAt=millis()+30000;
      home();
    }
  } else if (screen==HOME) {
    if (online && WiFi.status()!=WL_CONNECTED) {
      online=false;
      retryPending=true;
      retryAt=millis()+5000;
      notice="Link lost - retry in 5 seconds";
      home();
    } else if (retryPending && saved.name[0] && int32_t(millis()-retryAt)>=0) {
      join(false);
    }
  }
}

void setup() {
  Serial0.begin(115200,SERIAL_8N1,12,11);
  Serial0.println("AllStar-CYD Community 0.23.0");
  tlsMemory::begin();
  storage=prefs.begin("cyd-community",false);
  if (storage) { vpn::begin(prefs); vehicle::begin(prefs); switching=prefs.getBool("switchFav",true); }
  if (storage && configured()) {
    if (!prefs.isKey("keepNodes")) hub::protection=hub::legacyProtection(hub::hubNode());
    else if (prefs.getBytes("keepNodes",&hub::protection,sizeof hub::protection)!=sizeof hub::protection ||
             !hub::protection.valid(hub::hubNode())) {
      hub::protection={}; // Invalid policy blocks every command.
      setupRequested=true;
    }
  }
  for (int pin:{TFT_CS,TOUCH_CS,SD_CS,TFT_BL}) {
    pinMode(pin,OUTPUT);
    digitalWrite(pin,HIGH);
  }
  if (storage) brightness=prefs.getUChar("brightness",0)%3;
  if (brightness) analogWrite(TFT_BL,levels[brightness]);
  SPI.begin(6,2,7,-1);
  display.init(240,320);
  display.setSPISpeed(20000000);
  orientDisplay(storage && prefs.getBool("flip180",false));
  display.invertDisplay(false);
  graphics().setTextWrap(false);
  title(HOME,"AllStar-CYD 0.23.0");
  label(10,100,"Hold to recalibrate");
  int consecutive=0;
  for (int i=0;i<100 && consecutive<30;++i) {
    Point raw;
    consecutive=readRaw(raw)?consecutive+1:0;
    delay(15);
  }
  held=consecutive>=30;
  lastDown=millis();
  if (storage && prefs.isKey("wifi") && prefs.getBytesLength("wifi")==sizeof saved) {
    if (prefs.getBytes("wifi",&saved,sizeof saved)!=sizeof saved ||
        saved.name[32] || saved.password[63] || strlen(saved.password)<8) saved={};
  }
  if (frame.begin()) {
    surface=&frame;
    graphics().setTextWrap(false);
    Serial0.println("UI PSRAM frame ready");
  } else Serial0.println("UI direct display fallback");
  WiFi.persistent(false);
  webTrial=storage && portal::take(prefs,trialSettings);
  bool manual=storage && prefs.getBool("webOnce",false);
  if (manual) prefs.remove("webOnce");
  setupRequested=storage && !webTrial && (setupRequested || manual || !configured() || !saved.name[0]);
  if (!setupRequested) startStation();
  if (held || !storage || prefs.getBytesLength("touch")!=sizeof cal ||
      prefs.getBytes("touch",&cal,sizeof cal)!=sizeof cal || !cal.valid()) target();
  else resume();
}
void updateUI() {
  Point p;
  if (screen==WEB_SETUP) {
    Point xy;
    if (!portal::tick() || (tap(p) && cal.mapDisplay(p,xy,flipped) && xy.y>=194)) {
      portal::stop();
      startStation();
      resume();
    }
    delay(5);
    return;
  }
  if (tap(p)) press(p);
  hub::serviceControl(screen==CHOOSE || screen==MANUAL_CONFIRM || screen==DROP_GROUP,screen==HUB);
  if (screen==UPDATES) updateTick();
  if (screen==LOADING && !hub::busy()) hubScreen();
  else if (screen==LOADING && !showedAcceptance && hub::verifying()) {
    showedAcceptance=true;
    graphics().fillRect(0,156,320,44,bg);
    centered(0,170,320,"Accepted - checking link",mint,2);
  }

  if (polling && !hub::busy()) {
    polling=false;
    const auto &fresh=hub::view();
    bool usable=fresh.signedIn && fresh.count>=0 && !trust::pending() &&
                WiFi.status()==WL_CONNECTED && vpn::ready();
    if (screen==MANUAL && usable) {
      manualNumber();
    } else if (screen==CHOOSE && usable &&
               fresh.favorites.sameNodes(pollView.favorites) &&
               fresh.active==pollView.active && fresh.spokes==pollView.spokes) {
      choose(selected);
    } else {
      hubScreen(screen==HUB);
    }
    if (screen!=HUB) { deferred=false; return; }
    graphics().fillRect(300,4,18,14,bg);
    // Never replay an old selection against a different catalog or login.
    if (deferred && millis()-deferredAt<1500 && WiFi.status()==WL_CONNECTED &&
        fresh.signedIn==pollView.signedIn && fresh.reconnecting==pollView.reconnecting &&
        fresh.favorites.sameNodes(pollView.favorites)) press(deferredTap);
    deferred=false;
  }
  if (!polling && !hub::busy() && !vpn::ready() &&
      (screen==HUB || screen==CHOOSE || screen==OPTIONS || screen==DROP_GROUP || screen==MANUAL || screen==MANUAL_ACTION || screen==MANUAL_CONFIRM ||
       (screen==KEYS && entry!=NETWORK))) {
    wipeLogin();
    hub::clear();
    autoOpen=vehicle::enabled();
    notice="";
    home();
  }
  if (screen==HUB && !polling && !hub::busy() && millis()-lastPoll>=(hub::view().reconnecting?3000u:hub::view().count<0?20000u:5000u) &&
      !held && millis()-hubActivity>=700 &&
      (vehicle::enabled() || millis()-hubActivity<120000 || !hub::view().signedIn) && WiFi.status()==WL_CONNECTED) {
    pollView=hub::view();
    polling=true;
    graphics().fillCircle(309,10,4,mint);
    hub::refresh(false);
  }
  bool onHub=screen==HUB || screen==OPTIONS || screen==CHOOSE ||
             screen==DROP_GROUP || screen==MANUAL || screen==MANUAL_ACTION || screen==MANUAL_CONFIRM || (screen==KEYS && entry!=NETWORK);
  bool disconnected=WiFi.status()!=WL_CONNECTED;
  if (!onHub && !polling && !hub::busy() && screen!=LOADING &&
      hub::view().signedIn && (disconnected || millis()-hubActivity>120000)) hub::clear();
  if (!polling && onHub && (disconnected || millis()-hubActivity>120000) &&
      (disconnected || screen!=HUB || (!vehicle::enabled() && hub::view().signedIn))) {
    wipeLogin();
    hub::clear();
    if (!disconnected && (screen==HUB || vehicle::enabled())) {
      if (vehicle::enabled()) hub::resumeVehicle();
      else hub::refresh();
      loading();
    } else home();
  }
  tick();
  static uint32_t polled=0;
  if (millis()-polled>=300) {
    polled=millis();
    vpn::tick(online && WiFi.status()==WL_CONNECTED);
    if (!vpn::qrSize()) {
      qrHidden=false;
      if (screen==TAIL_QR) home();
    } else if (screen==HOME && !qrHidden) showTailQR();
    else if (screen==TAIL_QR && vpn::qrRevision()!=qrShown) showTailQR();
    if (screen==HOME && displayedVpn!=vpn::status()) vpnRow();
    if (screen==TAIL_MENU && displayedVpn!=vpn::status()) tailMenu();
    if (screen==HOME && online && autoOpen && vpn::ready()) openDashboard();
  }
}
void loop() {
  updateUI();
  frame.flush(display);
  static bool confirmed=false;
  if (!confirmed && millis()>=15000) {
    updates::confirmBoot();
    confirmed=true;
  }
  delay(5);
}
