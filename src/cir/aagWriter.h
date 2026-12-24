/****************************************************************************
  FileName     [ aagWriter.h ]
  PackageName  [ cir ]
  Synopsis     [ Writing a netlist as ASCII AIGER or as JSON ]
****************************************************************************/

#ifndef CIR_AAG_WRITER_H
#define CIR_AAG_WRITER_H

#include <iosfwd>

#include "netlist.h"

class SimState;

void writeAag(std::ostream& os, const Netlist& netlist);
// Only the fanin cone of "root", with "root" as the output.
void writeAagCone(std::ostream& os, const Netlist& netlist, CirGate* root);
// Everything the GUI draws.  The format is described in cirJson.cpp.
void writeJson(std::ostream& os, const Netlist& netlist, const SimState& sim);

#endif // CIR_AAG_WRITER_H
