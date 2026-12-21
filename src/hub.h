#pragma once
#include <stdint.h>
#include "site_config.h"
namespace vehicle { struct Session; }
namespace hub {
constexpr int capacity=32;
struct Channel { unsigned node; char call[15]; };
struct Catalog {
  int size;
  Channel rows[capacity];
  constexpr bool sameNodes(const Catalog &other) const {
    if (size!=other.size) return false;
    for (int i=0;i<size;++i) if (rows[i].node!=other.rows[i].node) return false;
    return true;
  }
};
inline unsigned hubNode(){return strtoul(site.node,nullptr,10);}
inline bool protectedNode(unsigned node) {
  return !configured() || node/10==hubNode()/10;
}
inline unsigned spokeBit(unsigned node) {
  return protectedNode(node) && node!=hubNode()?1u<<(node%10):0;
}
constexpr bool retained(unsigned required,unsigned current) {
  return (required & current)==required;
}
inline bool allowed(unsigned node) {
  return node>=2 && node<=9999999 && !protectedNode(node);
}
constexpr unsigned parseNumber(const char *text) {
  if (!text || !*text || *text=='0') return 0;
  unsigned n=0;
  while (*text) {
    if (*text<'0' || *text>'9' || n>999999) return 0;
    n=n*10+(*text++-'0');
  }
  return n;
}
enum class Action { None, Connect, Monitor, Drop, DropFavorites };
struct Plan {
  unsigned dropMask=0;
  unsigned target=0;
  Action action=Action::None;
  bool manual=false;
};
inline Plan manualPlan(unsigned node,Action action) {
  if (!allowed(node) || (action!=Action::Connect && action!=Action::Drop)) return {};
  return {0,node,action,true};
}
inline Plan plan(const Catalog &list,unsigned active,int index,Action action,bool replace) {
  unsigned safe=0;
  for (int i=0;i<list.size;++i) if (allowed(list.rows[i].node)) safe|=1u<<i;
  active&=safe;
  if (action==Action::DropFavorites) return {active,0,action};
  if (index<0 || index>=list.size || !allowed(list.rows[index].node)) return {};
  unsigned bit=1u<<index;
  if (action==Action::Drop) return {active&bit,0,action};
  if ((active&bit) || (action!=Action::Connect && action!=Action::Monitor)) return {};
  return {replace?active:0,list.rows[index].node,action};
}
struct Link {
  char node[16], call[15], mode;
};
constexpr int linkPages(int count) { return count>0?(count+3)/4:1; }
static_assert(linkPages(-1)==1 && linkPages(0)==1 && linkPages(4)==1 &&
              linkPages(5)==2 && linkPages(33)==9);
struct Snapshot {
  const char *status;
  const Link *links;
  int count;
  bool signedIn, rx, tx;
  unsigned spokes;
  unsigned active;
  char modes[capacity];
  Catalog favorites;
};
bool busy();
void refresh(bool sync=true);
void manual(unsigned node,Action action);
void resumeVehicle();

void control(int index,Action action,bool replace);
void login(const char *name,const char *pass);
void clear();
const Snapshot &view();
}
