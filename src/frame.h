#pragma once
#include <Adafruit_ST7789.h>

constexpr uint16_t stripMask(int y,int h) {
  if (h<=0 || y>=240 || y+h<=0) return 0;
  int first=y<0?0:y/16;
  int end=y+h>=240?15:(y+h+15)/16;
  return ((1u<<end)-1u) & ~((1u<<first)-1u);
}
static_assert(stripMask(0,240)==0x7fff && stripMask(239,1)==0x4000);
static_assert(stripMask(-3,4)==1 && stripMask(15,2)==3 && !stripMask(240,1));
static_assert((stripMask(0,48)|stripMask(192,48))==0x7007);

// The UI task owns both SPI chip selects. Draw into PSRAM, then transfer
// only changed scanlines. Hardware rotation stays on the ST7789.
class Frame final : public GFXcanvas16 {
  // Fifteen 16-row strips let keypad text and the Next button update
  // without retransmitting the unchanged keys between them.
  uint16_t strips=0;
  void dirty(int y,int h) { strips|=stripMask(y,h); }
public:
  Frame():GFXcanvas16(320,240,false) {}
  bool begin() {
    buffer=static_cast<uint16_t*>(ps_calloc(320*240,sizeof(uint16_t)));
    buffer_owned=buffer!=nullptr;
    return buffer!=nullptr;
  }
  void drawPixel(int16_t x,int16_t y,uint16_t c) override {
    dirty(y,1); GFXcanvas16::drawPixel(x,y,c);
  }
  void drawFastHLine(int16_t x,int16_t y,int16_t w,uint16_t c) override {
    dirty(y,1); GFXcanvas16::drawFastHLine(x,y,w,c);
  }
  void drawFastVLine(int16_t x,int16_t y,int16_t h,uint16_t c) override {
    if (h<0) { y+=h+1; h=-h; }
    dirty(y,h); GFXcanvas16::drawFastVLine(x,y,h,c);
  }
  void fillScreen(uint16_t c) override {
    dirty(0,240); GFXcanvas16::fillScreen(c);
  }
  void flush(Adafruit_ST7789 &panel) {
    if (!buffer || !strips) return;
    uint32_t started=millis();
    int rows=0;
    for (int i=0;i<15;) {
      if (!(strips&(1u<<i))) { ++i; continue; }
      int first=i;
      while (i<15 && (strips&(1u<<i))) ++i;
      int height=16*(i-first);
      panel.drawRGBBitmap(0,16*first,buffer+first*16*320,320,height);
      rows+=height;
    }
    strips=0;
    uint32_t elapsed=millis()-started;
    if (elapsed>=100) Serial0.printf("UI slow frame rows=%d ms=%lu\n",rows,(unsigned long)elapsed);
  }
};
