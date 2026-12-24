/****************************************************************************
  FileName     [ flatView.cpp ]
  PackageName  [ cir ]
  Synopsis     [ FlatView: a netlist as a core::FlatAig, and the way back ]
****************************************************************************/

#include "flatView.h"

FlatView::FlatView(const Netlist& netlist) : nodeOfId(netlist.numIds(), 0)
{
   aig.reserve(1 + netlist.pis().size() + netlist.dfsList().size());
   gateOf.push_back(netlist.const0());
   const auto record = [this](CirGate* g, core::Node n) {
      nodeOfId[g->getGid()] = n;
      gateOf.push_back(g);
   };
   for (CirPiGate* pi : netlist.pis()) record(pi, aig.addInput());
   for (unsigned id : netlist.undefs()) record(netlist.gate(id), aig.addInput());
   for (CirGate* g : netlist.dfsList())
      if (const CirAigGate* const a = g->asAig()) record(g, aig.addAnd(litOf(a->in0()), litOf(a->in1())));
}
