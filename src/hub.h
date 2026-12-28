#pragma once
#include <stdint.h>
#include "site_config.h"
#include "protected_nodes.h"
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
  return !configured() || protection.protects(hubNode(),node);
}
inline unsigned spokeBit(unsigned node) {
  return protection.nodeMask(node);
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
constexpr Plan manualFor(const Protection &rules,unsigned local,unsigned node,Action action) {
  if (node<2 || node>9999999 || rules.protects(local,node) || (action!=Action::Connect && action!=Action::Drop)) return {};
  return {0,node,action,true};
}
inline Plan manualPlan(unsigned node,Action action) {
  return manualFor(protection,hubNode(),node,action);
}
constexpr Plan planFor(const Protection &rules,unsigned local,const Catalog &list,unsigned active,int index,Action action,bool replace) {
  unsigned safe=0;
  for (int i=0;i<list.size;++i) {
    unsigned node=list.rows[i].node;
    if (node>=2 && node<=9999999 && !rules.protects(local,node)) safe|=1u<<i;
  }
  active&=safe;
  if (action==Action::DropFavorites) return {active,0,action};
  if (index<0 || index>=list.size || !(safe&(1u<<index))) return {};
  unsigned bit=1u<<index;
  if (action==Action::Drop) return {active&bit,0,action};
  if ((active&bit) || (action!=Action::Connect && action!=Action::Monitor)) return {};
  return {replace?active:0,list.rows[index].node,action};
}
inline Plan plan(const Catalog &list,unsigned active,int index,Action action,bool replace) {
  return planFor(protection,hubNode(),list,active,index,action,replace);
}
constexpr bool checkProtectedPlans() {
  constexpr Protection rules{123450,{54321,65431}};
  constexpr Catalog list{5,{{54321,{}},{123451,{}},{65431,{}},{123450,{}},{55555,{}}}};
  auto swap=planFor(rules,123450,list,15,4,Action::Connect,true);
  return swap.target==55555 && swap.dropMask==2 &&
    planFor(rules,123450,list,15,0,Action::DropFavorites,false).dropMask==2 &&
    !planFor(rules,123450,list,15,2,Action::Drop,false).dropMask &&
    !planFor(rules,123450,list,0,0,Action::Monitor,true).target &&
    !manualFor(rules,123450,54321,Action::Drop).target &&
    !manualFor(rules,123450,123450,Action::Connect).target &&
    !manualFor(rules,999,123451,Action::Drop).target &&
    manualFor(rules,123450,123451,Action::Connect).target==123451;
}
static_assert(checkProtectedPlans());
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
  bool signedIn, rx, tx, reconnecting;
  unsigned spokes;
  unsigned active;
  char modes[capacity];
  Catalog favorites;
};
bool busy();
bool verifying();
void prepareControl();
void serviceControl(bool selecting,bool onDashboard);
void refresh(bool sync=true);
void manual(unsigned node,Action action);
void resumeVehicle();

void control(int index,Action action,bool replace);
void login(const char *name,const char *pass);
void clear();
const Snapshot &view();
}
