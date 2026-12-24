/****************************************************************************
  FileName     [ cirDef.h ]
  PackageName  [ cir ]
  Synopsis     [ Types used by the whole cir package ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2012-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#ifndef CIR_DEF_H
#define CIR_DEF_H

#include <vector>

class CirGate;
class CirPiGate;
class CirPoGate;
class CirAigGate;
class Netlist;

using GateList = std::vector<CirGate*>;      // borrowed gates
using IdList   = std::vector<unsigned>;      // gate IDs

enum class GateType : unsigned char { Undef, Pi, Po, Aig, Const };

constexpr const char* gateTypeName(GateType t)
{
   switch (t) {
      case GateType::Undef: return "UNDEF";
      case GateType::Pi:    return "PI";
      case GateType::Po:    return "PO";
      case GateType::Aig:   return "AIG";
      case GateType::Const: return "CONST";
   }
   return "?";
}

#endif // CIR_DEF_H
