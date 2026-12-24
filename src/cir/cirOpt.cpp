/****************************************************************************
  FileName     [ cirOpt.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Sweep, optimize and strash ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

// Each command walks the netlist once and calls Netlist::merge() / remove();
// Netlist does the bookkeeping.  optimize and strash walk a COPY of the DFS
// list: merging does not change the copy, and removed gates stay in memory
// until commit().

#include "cirOpt.h"

#include <algorithm>
#include <iostream>
#include <unordered_map>

using std::cout;

void sweep(Netlist& netlist)
{
   std::vector<char> used(netlist.numIds(), 0);
   for (const CirGate* g : netlist.dfsList()) {
      used[g->getGid()] = 1;
      // UNDEF gates are not in the DFS list, only their fanouts are.
      for (unsigned i = 0; i < g->numFanins(); ++i) used[g->fanin(i).gateId()] = 1;
   }
   for (unsigned id = 1; id <= netlist.maxVar(); ++id) {
      CirGate* const g = netlist.gate(id);
      if (!g || used[id] || !(g->isAig() || g->isUndef())) continue;
      cout << "Sweeping: " << g->typeName() << "(" << id << ") removed...\n";
      netlist.remove(g);
   }
   netlist.commit();
}

namespace {

// What AND(a, b) simplifies to, or the null edge:
//    1 & b = b     0 & b = 0     a & a = a     a & !a = 0
CirGateV simplified(CirGateV a, CirGateV b, CirGateV zero)
{
   if (a.gate()->isConst()) return a.isInv() ? b : zero;
   if (b.gate()->isConst()) return b.isInv() ? a : zero;
   if (a == b)  return a;
   if (a == ~b) return zero;
   return CirGateV();
}

} // namespace

// One pass is enough: in DFS order the fanins of a gate are final when the
// gate is reached.
void optimize(Netlist& netlist)
{
   const CirGateV zero(netlist.const0());
   const GateList dfs = netlist.dfsList();
   for (CirGate* g : dfs) {
      const CirAigGate* const aig = g->asAig();
      if (!aig) continue;
      const CirGateV result = simplified(aig->in0(), aig->in1(), zero);
      if (!result) continue;
      cout << "Simplifying: " << (result.isInv() ? "!" : "") << result.gateId()
           << " merging " << g->getGid() << "...\n";
      netlist.merge(g, result);
   }
   netlist.commit();
}

namespace {

// The two fanins in a fixed order, so that AND(a, b) and AND(b, a) are equal.
struct FaninPair
{
   std::uintptr_t low, high;
   explicit FaninPair(const CirAigGate& g)
      : low(std::min(g.in0().bits(), g.in1().bits())), high(std::max(g.in0().bits(), g.in1().bits())) {}
   bool operator==(const FaninPair& o) const { return low == o.low && high == o.high; }
};

struct FaninPairHash
{
   size_t operator()(const FaninPair& p) const {
      return p.low * 0x9E3779B97F4A7C15ULL ^ (p.high + (p.high >> 17)); }
};

} // namespace

// Fanins first again: two gates that become identical because of an earlier
// merge are found in the same pass.
void strash(Netlist& netlist)
{
   std::unordered_map<FaninPair, CirGate*, FaninPairHash> table;
   table.reserve(netlist.dfsList().size());
   const GateList dfs = netlist.dfsList();
   for (CirGate* g : dfs) {
      const CirAigGate* const aig = g->asAig();
      if (!aig) continue;
      const auto [it, isNew] = table.try_emplace(FaninPair(*aig), g);
      if (isNew) continue;
      cout << "Strashing: " << it->second->getGid() << " merging " << g->getGid() << "...\n";
      netlist.merge(g, CirGateV(it->second));
   }
   netlist.commit();
}
