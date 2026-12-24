/****************************************************************************
  FileName     [ cirReport.cpp ]
  PackageName  [ cir ]
  Synopsis     [ What CIRPrint and CIRGate show ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include "cirReport.h"

#include <iomanip>
#include <ostream>
#include <sstream>

using std::left;
using std::ostream;
using std::right;
using std::setw;
using std::string;

//----------------------------------------------------------------------
//    CIRPrint
//----------------------------------------------------------------------
void printSummary(ostream& os, const Netlist& n)
{
   const size_t pi = n.pis().size(), po = n.pos().size(), aig = n.numAigs();
   const auto row = [&os](const char* name, size_t count) {
      os << "  " << setw(7) << left << name << setw(7) << right << count << '\n'; };
   os << "\nCircuit Statistics\n==================\n";
   row("PI", pi);
   row("PO", po);
   row("AIG", aig);
   os << "------------------\n";
   row("Total", pi + po + aig);
}

void printNetlist(ostream& os, const Netlist& n)
{
   os << '\n';
   size_t i = 0;
   for (const CirGate* g : n.dfsList()) {
      os << "[" << i++ << "] ";
      g->printGate(os);
   }
}

namespace {

template <class Gates>
void printIds(ostream& os, const char* title, const Gates& gates)
{
   os << title;
   for (const auto* g : gates) os << ' ' << g->getGid();
   os << '\n';
}

void printIds(ostream& os, const char* title, const IdList& ids)
{
   if (ids.empty()) return;
   os << title;
   for (unsigned id : ids) os << ' ' << id;
   os << '\n';
}

} // namespace

void printPIs(ostream& os, const Netlist& n) { printIds(os, "PIs of the circuit:", n.pis()); }
void printPOs(ostream& os, const Netlist& n) { printIds(os, "POs of the circuit:", n.pos()); }

void printFloatGates(ostream& os, const Netlist& n)
{
   printIds(os, "Gates with floating fanin(s):", n.floating());
   printIds(os, "Gates defined but not used  :", n.unused());
}

void printFecGroups(ostream& os, const SimState& sim)
{
   size_t i = 0;
   for (const IdList& group : sim.groups()) {
      os << "[" << i++ << "]";
      for (unsigned lit : group) os << ' ' << (lit & 1 ? "!" : "") << lit / 2;
      os << '\n';
   }
}

//----------------------------------------------------------------------
//    CIRGate
//----------------------------------------------------------------------
namespace {

// 64 bits, the last pattern first, in groups of 8: "00001111_..."
string bitString(core::Word v)
{
   string s;
   for (int bit = 63; bit >= 0; --bit) {
      s += char('0' + ((v >> bit) & 1));
      if (bit % 8 == 0 && bit != 0) s += '_';
   }
   return s;
}

} // namespace

void printGateInfo(ostream& os, const SimState& sim, const CirGate& g)
{
   const string line(80, '=');
   const unsigned id = g.getGid();
   os << line << "\n= " << g.typeName() << "(" << id << ")";
   if (!g.getName().empty()) os << "\"" << g.getName() << "\"";
   os << ", line " << g.getLineNo() << "\n= FECs:";
   if (const unsigned group = sim.groupOf(id); group != SimState::kNoGroup)
      for (unsigned lit : sim.groups()[group])
         if (lit / 2 != id) os << (((lit & 1) != 0) != sim.isInverted(id) ? " !" : " ") << lit / 2;
   os << "\n= Value: " << bitString(sim.value(id)) << '\n' << line << '\n';
}

namespace {

// Prints a gate and, below it, its fanins or fanouts down to a level.  A
// gate whose subtree was printed before gets "(*)" instead.
class TreePrinter
{
public:
   enum Direction { Fanins, Fanouts };
   TreePrinter(ostream& os, const Netlist& n, Direction d, int maxLevel)
      : _os(os), _netlist(n), _direction(d), _maxLevel(maxLevel), _printed(n.numIds(), 0) {}

   void print(const CirGate& g, int level = 0, bool inv = false) {
      if (level > 0) _os << setw(level * 2) << ' ';
      _os << (inv ? "!" : "") << g.typeName() << " " << g.getGid();
      if (level == _maxLevel) { _os << '\n'; return; }
      const GateList& fanouts = _netlist.fanouts(g.getGid());
      const size_t children = _direction == Fanins ? g.numFanins() : fanouts.size();
      if (_printed[g.getGid()] && children != 0) { _os << " (*)\n"; return; }
      _os << '\n';
      _printed[g.getGid()] = 1;
      for (size_t i = 0; i < children; ++i) {
         if (_direction == Fanins) {
            const CirGateV e = g.fanin(unsigned(i));
            print(*e.gate(), level + 1, e.isInv());
         }
         else print(*fanouts[i], level + 1, edgeInverted(g, *fanouts[i]));
      }
   }

private:
   // The inversion of the first edge from g into "fanout".
   static bool edgeInverted(const CirGate& g, const CirGate& fanout) {
      for (unsigned i = 0; i < fanout.numFanins(); ++i)
         if (fanout.fanin(i).gate() == &g) return fanout.fanin(i).isInv();
      return false;
   }

   ostream&          _os;
   const Netlist&    _netlist;
   const Direction   _direction;
   const int         _maxLevel;
   std::vector<char> _printed;          // index: gate ID
};

} // namespace

void printFaninTree(ostream& os, const Netlist& n, const CirGate& g, int level)
{
   TreePrinter(os, n, TreePrinter::Fanins, level).print(g);
}

void printFanoutTree(ostream& os, const Netlist& n, const CirGate& g, int level)
{
   TreePrinter(os, n, TreePrinter::Fanouts, level).print(g);
}
