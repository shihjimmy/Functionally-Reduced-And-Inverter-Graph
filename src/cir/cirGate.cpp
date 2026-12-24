/****************************************************************************
  FileName     [ cirGate.cpp ]
  PackageName  [ cir ]
  Synopsis     [ The gates of a netlist, and the edges between them ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include "cirGate.h"

#include <iomanip>
#include <iostream>

using std::ostream;

ostream& operator << (ostream& os, const CirGateV& e)
{
   return os << (e.isFloat() ? "*" : "") << (e.isInv() ? "!" : "") << e.gateId();
}

const std::string& CirGate::getName() const
{
   static const std::string none;
   return none;
}

namespace {

ostream& printTypeAndId(ostream& os, const CirGate& g)
{
   return os << std::setw(4) << std::left << g.typeName() << g.getGid();
}

ostream& printName(ostream& os, const std::string& name)
{
   if (!name.empty()) os << " (" << name << ")";
   return os;
}

} // namespace

void CirGate::printGate(ostream& os) const { printTypeAndId(os, *this) << '\n'; }

void CirPiGate::printGate(ostream& os) const
{
   printName(printTypeAndId(os, *this), _name) << '\n';
}

void CirPoGate::printGate(ostream& os) const
{
   printName(printTypeAndId(os, *this) << " " << _in0, _name) << '\n';
}

void CirAigGate::printGate(ostream& os) const
{
   printTypeAndId(os, *this) << " " << _in0 << " " << _in1 << '\n';
}
