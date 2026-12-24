/****************************************************************************
  FileName     [ flatView.h ]
  PackageName  [ cir ]
  Synopsis     [ FlatView: a netlist as a core::FlatAig, and the way back ]
****************************************************************************/

#ifndef CIR_FLAT_VIEW_H
#define CIR_FLAT_VIEW_H

#include <vector>

#include "flatAig.h"
#include "netlist.h"

// A snapshot: it does not follow later changes of the netlist.  It has the
// constant, all PIs, all UNDEF gates and the AIG gates of the DFS list.  POs
// have no node; a PO is the literal that drives it.
struct FlatView
{
   explicit FlatView(const Netlist& netlist);

   core::Lit litOf(CirGateV e) const { return core::makeLit(nodeOfId[e.gateId()], e.isInv()); }
   CirGateV  edgeOf(core::Lit l) const {
      return CirGateV(gateOf[core::nodeOf(l)], core::isInverted(l)); }

   core::FlatAig           aig;
   std::vector<core::Node> nodeOfId;     // index: gate ID (0 if the gate has no node)
   GateList                gateOf;       // index: node
};

#endif // CIR_FLAT_VIEW_H
