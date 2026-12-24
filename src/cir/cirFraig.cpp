/****************************************************************************
  FileName     [ cirFraig.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Fraig: merge gates that compute the same function ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2012-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include <iostream>

#include "cirOpt.h"
#include "flatView.h"
#include "satSweeper.h"

using std::cout;

// core::SatSweeper finds the equal nodes; here its answer is applied to the
// netlist.  A replacement always comes earlier in DFS order than the gate it
// replaces, so a merge can never create a loop.
void fraig(Netlist& netlist)
{
   const FlatView view(netlist);
   // An undefined signal can have any value: it is a free input for the
   // proofs, but nothing may be replaced by it.
   std::vector<char> isUndef(view.aig.size(), 0);
   for (unsigned id : netlist.undefs()) isUndef[view.nodeOfId[id]] = 1;

   core::SatSweeper sweeper(view.aig, std::move(isUndef));
   const std::vector<core::Lit> replacement = sweeper.run();

   for (core::Node n = 0; n < view.aig.size(); ++n) {
      if (replacement[n] == core::makeLit(n)) continue;
      const CirGateV r = view.edgeOf(replacement[n]);
      cout << "Fraig: " << r.gateId() << " merging " << (r.isInv() ? "!" : "")
           << view.gateOf[n]->getGid() << "...\n";
      netlist.merge(view.gateOf[n], r);
   }
   netlist.commit();
   if (const std::size_t n = sweeper.stats().givenUp)
      cout << "Fraig: gave up on " << n << " pair(s) that are too hard to decide.\n";
}
