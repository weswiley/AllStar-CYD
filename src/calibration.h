#pragma once
#include <cmath>

struct Point { int x, y; };
constexpr Point targets[] = {{20,20},{299,20},{299,219},{20,219},{160,120}};

// Calibration stays in the original landscape coordinate system.
constexpr Point orientPoint(Point p,bool flipped) {
  return flipped ? Point{319-p.x,239-p.y} : p;
}
static_assert(orientPoint({0,0},true).x==319 && orientPoint({0,0},true).y==239);
static_assert(orientPoint({319,239},true).x==0 && orientPoint({319,239},true).y==0);

// Invert the two averaged raw edge vectors. Handles swapped and reversed axes.
struct Calibration {
  Point samples[5];
  constexpr bool map(Point raw, Point &out) const {
    auto a=samples[0], b=samples[1], c=samples[2], d=samples[3];
    float ux=(b.x+c.x-a.x-d.x)/2.f, uy=(b.y+c.y-a.y-d.y)/2.f;
    float vx=(d.x+c.x-a.x-b.x)/2.f, vy=(d.y+c.y-a.y-b.y)/2.f;
    float det=ux*vy-uy*vx;
    if (det>-1000000.f && det<1000000.f) return false;
    float x=raw.x-(a.x+b.x+c.x+d.x)/4.f;
    float y=raw.y-(a.y+b.y+c.y+d.y)/4.f;
    out={int(0.5f+(159.5f+279*(x*vy-y*vx)/det)),
         int(0.5f+(119.5f+199*(y*ux-x*uy)/det))};
    return true;
  }

  constexpr bool mapDisplay(Point raw,Point &out,bool flipped) const {
    if (!map(raw,out) || out.x<0 || out.x>=320 || out.y<0 || out.y>=240) return false;
    out=orientPoint(out,flipped);
    return true;
  }

  constexpr bool valid() const {
    for (auto p:samples)
      if (p.x<=0 || p.x>=4095 || p.y<=0 || p.y>=4095) return false;
    for (int i=0;i<5;++i) {
      Point p{};
      if (!map(samples[i],p) || (p.x-targets[i].x)*(p.x-targets[i].x)>144 ||
          (p.y-targets[i].y)*(p.y-targets[i].y)>144) return false;
    }
    return true;
  }
};

// Exercise all eight orientations at build time, without needing a board.
constexpr bool checkCalibration() {
  for (int mode=0;mode<8;++mode) {
    Calibration c{};
    for (int i=0;i<5;++i) {
      int x=400+targets[i].x*10, y=500+targets[i].y*12;
      if (mode&1) x=4095-x;
      if (mode&2) y=4095-y;
      c.samples[i]=(mode&4)?Point{y,x}:Point{x,y};
    }
    if (!c.valid()) return false;
    for (int i=0;i<5;++i) for (int flip=0;flip<2;++flip) {
      Point xy{};
      auto t=orientPoint(targets[i],flip);
      if (!c.mapDisplay(c.samples[i],xy,flip) || xy.x!=t.x || xy.y!=t.y) return false;
      auto original=orientPoint(t,flip);
      if (original.x!=targets[i].x || original.y!=targets[i].y) return false;
    }
    c.samples[4]=c.samples[0];
    if (c.valid()) return false;
    c.samples[1]=c.samples[0];
    c.samples[2]=c.samples[3];
    if (c.valid()) return false;
  }
  return true;
}
static_assert(checkCalibration(),"Calibration mapping failed");
