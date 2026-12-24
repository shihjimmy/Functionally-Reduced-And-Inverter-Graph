/****************************************************************************
  FileName     [ cirJson.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Export the circuit as JSON (for the GUI front end) ]
****************************************************************************/

#include <ostream>
#include "aagWriter.h"
#include "simState.h"

using namespace std;

/**************************************************************************
   JSON format (one object, written by "CIRJson"):
   {
     "gates": [ { "id": 4, "type": "AIG", "line": 7, "name": "x",
                  "in": [[2, 0], [3, 1]],     // [fanin id, inverted?]
                  "dfs": 2,                   // position in DFS list, -1 if
                                              // unreachable from the POs
                  "fec": 3 }, ... ],          // FEC group index, -1 if none
     "pis": [ids...], "pos": [ids...],
     "fec": [[litIds...], ...],               // the FEC groups
     "floating": [ids...], "unused": [ids...],
     "stats": { "pi": n, "po": n, "aig": n }
   }
   Gates are listed in ascending ID order; removed IDs are absent.
**************************************************************************/

static void
writeJsonString(ostream& os, const char* s)
{
   os << '"';
   for (; *s; ++s) {
      const unsigned char c = *s;
      if (c == '"' || c == '\\') os << '\\' << c;
      else if (c < 0x20) os << ' ';
      else os << c;
   }
   os << '"';
}

static void
writeIdArray(ostream& os, const IdList& ids)
{
   os << '[';
   for (size_t i = 0; i < ids.size(); ++i) os << (i ? "," : "") << ids[i];
   os << ']';
}

void
writeJson(ostream& os, const Netlist& netlist, const SimState& sim)
{
   vector<int> dfsPos(netlist.numIds(), -1);
   for (size_t i = 0; i < netlist.dfsList().size(); ++i)
      dfsPos[netlist.dfsList()[i]->getGid()] = int(i);

   os << "{\"gates\":[";
   bool first = true;
   for (unsigned id = 0; id < netlist.numIds(); ++id) {
      const CirGate* const g = netlist.gate(id);
      if (!g) continue;
      os << (first ? "" : ",") << "\n{\"id\":" << id
         << ",\"type\":\"" << g->typeName() << "\",\"line\":" << g->getLineNo();
      first = false;
      if (!g->getName().empty()) { os << ",\"name\":"; writeJsonString(os, g->getName().c_str()); }
      os << ",\"in\":[";
      for (unsigned i = 0; i < g->numFanins(); ++i) {
         const CirGateV in = g->fanin(i);
         os << (i ? "," : "") << '[' << in.gateId() << ',' << in.isInv() << ']';
      }
      const unsigned group = sim.groupOf(id);
      os << "],\"dfs\":" << dfsPos[id]
         << ",\"fec\":" << (group == SimState::kNoGroup ? -1 : int(group)) << '}';
   }
   const auto writeGateIds = [&os](const auto& gates) {
      const char* separator = "";
      for (const auto* g : gates) { os << separator << g->getGid(); separator = ","; }
   };
   os << "],\n\"pis\":[";
   writeGateIds(netlist.pis());
   os << "],\"pos\":[";
   writeGateIds(netlist.pos());
   os << "],\n\"fec\":[";
   for (size_t i = 0; i < sim.groups().size(); ++i) {
      os << (i ? "," : "");
      writeIdArray(os, sim.groups()[i]);
   }
   os << "],\"floating\":";
   writeIdArray(os, netlist.floating());
   os << ",\"unused\":";
   writeIdArray(os, netlist.unused());
   os << ",\"stats\":{\"pi\":" << netlist.pis().size() << ",\"po\":" << netlist.pos().size()
      << ",\"aig\":" << netlist.numAigs() << "}}";
}
