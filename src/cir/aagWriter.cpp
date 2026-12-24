/****************************************************************************
  FileName     [ aagWriter.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Writing a netlist as ASCII AIGER ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include "aagWriter.h"

#include <algorithm>
#include <ostream>

using std::ostream;

namespace {

void writeAnds(ostream& os, const GateList& gates)
{
   for (const CirGate* g : gates)
      if (const CirAigGate* const aig = g->asAig())
         os << aig->getGid() * 2 << ' ' << aig->in0().litId() << ' ' << aig->in1().litId() << '\n';
}

size_t countAigs(const GateList& gates)
{
   return size_t(std::count_if(gates.begin(), gates.end(), [](const CirGate* g) { return g->isAig(); }));
}

} // namespace

void writeAag(ostream& os, const Netlist& n)
{
   os << "aag " << n.maxVar() << ' ' << n.pis().size() << " 0 " << n.pos().size() << ' '
      << countAigs(n.dfsList()) << '\n';
   for (const CirPiGate* pi : n.pis()) os << pi->getGid() * 2 << '\n';
   for (const CirPoGate* po : n.pos()) os << po->in0().litId() << '\n';
   writeAnds(os, n.dfsList());
   for (size_t i = 0; i < n.pis().size(); ++i)
      if (!n.pis()[i]->getName().empty()) os << 'i' << i << ' ' << n.pis()[i]->getName() << '\n';
   for (size_t i = 0; i < n.pos().size(); ++i)
      if (!n.pos()[i]->getName().empty()) os << 'o' << i << ' ' << n.pos()[i]->getName() << '\n';
   os << "c\nAAG output by Chung-Yang (Ric) Huang\n" << std::flush;
}

void writeAagCone(ostream& os, const Netlist& n, CirGate* root)
{
   GateList cone;
   std::vector<char> inCone(n.numIds(), 0);
   n.appendCone(root, inCone, cone);

   unsigned maxId = 0;
   for (const CirGate* g : cone) maxId = std::max(maxId, g->getGid());
   std::vector<const CirPiGate*> pis;
   for (const CirPiGate* pi : n.pis())
      if (inCone[pi->getGid()]) pis.push_back(pi);

   os << "aag " << maxId << ' ' << pis.size() << " 0 1 " << countAigs(cone) << '\n';
   for (const CirPiGate* pi : pis) os << pi->getGid() * 2 << '\n';
   os << root->getGid() * 2 << '\n';
   writeAnds(os, cone);
   // As in the reference program, "i" counts only the PIs that have a name.
   size_t i = 0;
   for (const CirPiGate* pi : pis)
      if (!pi->getName().empty()) os << 'i' << i++ << ' ' << pi->getName() << '\n';
   os << "o0 " << root->getGid() << "\nc\nWrite gate (" << root->getGid()
      << ") by Chung-Yang (Ric) Huang\n" << std::flush;
}
