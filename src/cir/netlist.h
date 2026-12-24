/****************************************************************************
  FileName     [ netlist.h ]
  PackageName  [ cir ]
  Synopsis     [ Netlist: owns the gates, and keeps them consistent ]
****************************************************************************/

#ifndef CIR_NETLIST_H
#define CIR_NETLIST_H

#include <memory>
#include <string>
#include <vector>

#include "cirGate.h"

// The circuit as a graph of gates.
//
// Ownership: a Netlist owns its gates (unique_ptr).  Every CirGate* handed
// out is borrowed: use it, never delete it.
//
// Editing: merge() and remove() change the graph; commit() ends an edit.
// Between the first change and commit(), removed gates stay in memory, so
// an algorithm may keep walking a list that still contains them.  The derived
// lists (DFS order, floating, unused...) are only valid after commit().
class Netlist
{
public:
   // An empty netlist with room for the IDs of an AIGER file: 0 is constant 0,
   // 1..maxVar are the variables, and the POs follow.
   Netlist(unsigned maxVar, unsigned numPis, unsigned numPos);

   // --- Building (AagReader) ---
   CirPiGate*  addPi(unsigned index, unsigned id, unsigned lineNo);
   CirPoGate*  addPo(unsigned index, unsigned lineNo);
   CirAigGate* addAig(unsigned id, unsigned lineNo);
   // The edge for a literal of the file; a variable without a gate gets an
   // UNDEF gate.
   CirGateV    edgeForLiteral(unsigned lit);
   void        connect(CirAigGate* g, CirGateV in0, CirGateV in1);
   void        connect(CirPoGate* g, CirGateV in0);

   // --- Looking up ---
   unsigned numIds() const  { return unsigned(_gates.size()); }
   unsigned maxVar() const  { return _maxVar; }
   unsigned numAigs() const { return _numAigs; }
   CirGate* gate(unsigned id) const { return id < _gates.size() ? _gates[id].get() : nullptr; }
   CirGate* const0() const { return _gates[0].get(); }
   const std::vector<CirPiGate*>& pis() const { return _pis; }
   const std::vector<CirPoGate*>& pos() const { return _pos; }
   const GateList& fanouts(unsigned id) const { return _fanouts[id]; }   // one entry per edge

   // --- Derived lists ---
   // Every gate the POs depend on, fanins first (UNDEF gates left out).
   const GateList& dfsList() const { return _dfsList; }
   const IdList& undefs() const    { return _undefs; }
   const IdList& floating() const  { return _floating; }    // gates with an UNDEF fanin
   const IdList& unused() const    { return _unused; }      // gates without fanouts
   // The gates that "root" depends on and that are not marked in "seen" yet
   // (indexed by ID), appended to "out", fanins first.
   void appendCone(CirGate* root, std::vector<char>& seen, GateList& out) const;

   // --- Editing ---
   void merge(CirGate* old, CirGateV replacement);     // fanouts move, then old is removed
   void remove(CirGate* g);
   void commit();

   // "" if everything above is consistent, otherwise what is wrong.
   [[nodiscard]] std::string checkInvariants() const;

private:
   friend struct NetlistTestPeer;          // unit tests break a netlist on purpose

   bool isLive(const CirGate* g) const { return _gates[g->getGid()].get() == g; }
   void dropRemovedFanouts();
   void collectUndefs();
   void collectFloating();
   void collectUnused();

   std::vector<std::unique_ptr<CirGate>> _gates;       // index: gate ID
   std::vector<std::unique_ptr<CirGate>> _removed;     // freed by commit()

   unsigned                _maxVar;
   unsigned                _numAigs = 0;
   std::vector<CirPiGate*> _pis;
   std::vector<CirPoGate*> _pos;
   std::vector<GateList>   _fanouts;                   // index: gate ID
   std::vector<char>       _fanoutsStale;              // may contain removed gates

   GateList                _dfsList;
   IdList                  _undefs, _floating, _unused;   // ascending
};

#endif // CIR_NETLIST_H
