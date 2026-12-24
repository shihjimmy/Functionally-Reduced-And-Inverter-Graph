/****************************************************************************
  FileName     [ netlist.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Netlist: owns the gates, and keeps them consistent ]
****************************************************************************/

#include "netlist.h"

#include <algorithm>
#include <cassert>

//----------------------------------------------------------------------
//    Building
//----------------------------------------------------------------------
Netlist::Netlist(unsigned maxVar, unsigned numPis, unsigned numPos)
   : _gates(std::size_t(maxVar) + numPos + 1), _maxVar(maxVar),
     _pis(numPis, nullptr), _pos(numPos, nullptr),
     _fanouts(_gates.size()), _fanoutsStale(_gates.size(), 0)
{
   _gates[0] = std::make_unique<CirConstGate>();
}

CirPiGate* Netlist::addPi(unsigned index, unsigned id, unsigned lineNo)
{
   auto g = std::make_unique<CirPiGate>(id, lineNo);
   _pis[index] = g.get();
   _gates[id] = std::move(g);
   return _pis[index];
}

CirPoGate* Netlist::addPo(unsigned index, unsigned lineNo)
{
   const unsigned id = _maxVar + 1 + index;
   auto g = std::make_unique<CirPoGate>(id, lineNo);
   _pos[index] = g.get();
   _gates[id] = std::move(g);
   return _pos[index];
}

CirAigGate* Netlist::addAig(unsigned id, unsigned lineNo)
{
   auto g = std::make_unique<CirAigGate>(id, lineNo);
   CirAigGate* const borrowed = g.get();
   _gates[id] = std::move(g);
   ++_numAigs;
   return borrowed;
}

CirGateV Netlist::edgeForLiteral(unsigned lit)
{
   const unsigned id = lit / 2;
   if (!_gates[id]) _gates[id] = std::make_unique<CirUndefGate>(id);
   return CirGateV(_gates[id].get(), lit % 2 != 0);
}

void Netlist::connect(CirAigGate* g, CirGateV in0, CirGateV in1)
{
   g->setIn0(in0);
   g->setIn1(in1);
   _fanouts[in0.gateId()].push_back(g);
   _fanouts[in1.gateId()].push_back(g);
}

void Netlist::connect(CirPoGate* g, CirGateV in0)
{
   g->setIn0(in0);
   _fanouts[in0.gateId()].push_back(g);
}

//----------------------------------------------------------------------
//    Editing
//----------------------------------------------------------------------
void Netlist::merge(CirGate* old, CirGateV replacement)
{
   CirGate* const driver = replacement.gate();
   assert(driver != old && isLive(driver));

   GateList moved;
   moved.swap(_fanouts[old->getGid()]);
   remove(old);

   GateList& fanouts = _fanouts[driver->getGid()];
   for (CirGate* g : moved) {
      if (!isLive(g)) continue;
      g->replaceFanin(old, replacement);
      fanouts.push_back(g);
   }
}

// The fanout lists of g's fanins still contain g; commit() cleans all of them
// in one pass.  (Searching each list here would take quadratic time for a
// gate with many fanouts.)
void Netlist::remove(CirGate* g)
{
   assert(isLive(g));
   for (unsigned i = 0; i < g->numFanins(); ++i) _fanoutsStale[g->fanin(i).gateId()] = 1;
   const unsigned id = g->getGid();
   GateList().swap(_fanouts[id]);
   if (g->isAig()) --_numAigs;
   _removed.push_back(std::move(_gates[id]));
}

void Netlist::commit()
{
   dropRemovedFanouts();
   collectUndefs();
   _removed.clear();                      // here the removed gates are freed

   _dfsList.clear();
   std::vector<char> seen(_gates.size(), 0);
   for (CirPoGate* po : _pos) appendCone(po, seen, _dfsList);

   collectFloating();
   collectUnused();
}

void Netlist::dropRemovedFanouts()
{
   if (_removed.empty()) return;
   for (unsigned id = 0; id < numIds(); ++id) {
      if (!_fanoutsStale[id]) continue;
      GateList& f = _fanouts[id];
      f.erase(std::remove_if(f.begin(), f.end(),
                             [this](const CirGate* g) { return !isLive(g); }), f.end());
      _fanoutsStale[id] = 0;
   }
}

// An UNDEF gate exists only because another gate refers to it.
void Netlist::collectUndefs()
{
   _undefs.clear();
   for (unsigned id = 1; id <= _maxVar; ++id) {
      CirGate* const g = gate(id);
      if (!g || !g->isUndef()) continue;
      if (_fanouts[id].empty()) remove(g);
      else _undefs.push_back(id);
   }
}

//----------------------------------------------------------------------
//    Derived lists
//----------------------------------------------------------------------
// Post-order depth-first walk with its own stack: a recursive one would
// overflow the call stack on a deep circuit.
void Netlist::appendCone(CirGate* root, std::vector<char>& seen, GateList& out) const
{
   struct Frame { CirGate* gate; unsigned nextFanin; };
   if (seen[root->getGid()] || root->isUndef()) return;
   seen[root->getGid()] = 1;
   std::vector<Frame> stack(1, Frame{ root, 0 });
   while (!stack.empty()) {
      Frame& top = stack.back();
      if (top.nextFanin == top.gate->numFanins()) {
         out.push_back(top.gate);
         stack.pop_back();
         continue;
      }
      CirGate* const f = top.gate->fanin(top.nextFanin++).gate();
      if (seen[f->getGid()] || f->isUndef()) continue;
      seen[f->getGid()] = 1;
      stack.push_back({ f, 0 });          // "top" is not valid after this
   }
}

void Netlist::collectFloating()
{
   _floating.clear();
   for (unsigned undef : _undefs)
      for (const CirGate* g : _fanouts[undef]) _floating.push_back(g->getGid());
   std::sort(_floating.begin(), _floating.end());
   _floating.erase(std::unique(_floating.begin(), _floating.end()), _floating.end());
}

void Netlist::collectUnused()
{
   _unused.clear();
   for (unsigned id = 1; id <= _maxVar; ++id)
      if (_gates[id] && _fanouts[id].empty()) _unused.push_back(id);
}
