#pragma once
#include <stdint.h>

namespace hub {
struct Protection {
  unsigned owner;
  unsigned nodes[32];

  constexpr unsigned nodeMask(unsigned node) const {
    if (node<2) return 0;
    for (unsigned i=0;i<32 && nodes[i];++i)
      if (nodes[i]==node) return 1u<<i;
    return 0;
  }
  constexpr bool valid(unsigned local) const {
    if (owner<2 || owner>9999999 || owner!=local) return false;
    for (unsigned i=0;i<32;++i)
      if (nodes[i] && (nodes[i]>9999999 || nodes[i]==owner || nodeMask(nodes[i])!=(1u<<i))) return false;
    return true;
  }
  constexpr bool protects(unsigned local,unsigned n) const {
    return !owner || owner!=local || n==local || nodeMask(n);
  }
  constexpr bool removes(const Protection &old) const {
    for (auto n:old.nodes) if (n && n!=owner && !nodeMask(n)) return true;
    return false;
  }
};
constexpr bool space(char c){return c==' ' || c=='\t' || c=='\n' || c=='\r';}
constexpr bool parseProtection(unsigned owner,const char *s,Protection &out) {
  out={owner,{}};
  unsigned count=0;
  while (space(*s)) ++s;
  while (*s) {
    if (*s<'1' || *s>'9' || count==32) return false;
    unsigned n=0;
    while (*s>='0' && *s<='9') {
      if (n>999999) return false;
      n=n*10+(*s++-'0');
    }
    out.nodes[count++]=n;
    if (*s && !space(*s) && *s!=',') return false;
    while (space(*s)) ++s;
    if (*s==',') {
      ++s;
      while (space(*s)) ++s;
      if (!*s) return false;
    }
  }
  return out.valid(owner);
}
constexpr Protection legacyProtection(unsigned local) {
  Protection out{local,{}};
  unsigned count=0;
  for(unsigned i=0;i<10;++i) {
    unsigned n=local/10*10+i;
    if(n>=2 && n!=local) out.nodes[count++]=n;
  }
  return out;
}
constexpr bool protectionChecks() {
  Protection p{};
  if (!parseProtection(123450,"",p) || !p.protects(123450,123450) || p.protects(123450,123451)) return false;
  auto old=legacyProtection(123450);
  if (!old.nodeMask(123451) || !old.nodeMask(123459) || !p.removes(old)) return false;
  if (!parseProtection(123450," 22,  33332\n123451 9999999 ",p) ||
      p.nodeMask(22)!=1 || p.nodeMask(33332)!=2 || p.nodeMask(123451)!=4 || p.nodeMask(9999999)!=8 ||
      !p.protects(123450,33332) || p.protects(123450,123452) || !p.protects(44,66)) return false;
  if (!parseProtection(100,"2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33",p)
      || p.nodeMask(33)!=0x80000000u) return false;
  return !parseProtection(100,"2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 34",p)
    && !parseProtection(100,"123,123",p) && !parseProtection(100,"0123",p)
    && !parseProtection(100,"100",p) && !parseProtection(100,"1",p)
    && !parseProtection(100,"12X",p) && !parseProtection(100,"123,",p)
    && !parseProtection(100,"10000000",p);
}
static_assert(protectionChecks());
inline Protection protection{};
}
