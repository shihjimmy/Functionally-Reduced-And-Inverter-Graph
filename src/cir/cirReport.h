/****************************************************************************
  FileName     [ cirReport.h ]
  PackageName  [ cir ]
  Synopsis     [ What CIRPrint and CIRGate show ]
****************************************************************************/

#ifndef CIR_REPORT_H
#define CIR_REPORT_H

#include <iosfwd>

#include "netlist.h"
#include "simState.h"

void printSummary(std::ostream& os, const Netlist& netlist);
void printNetlist(std::ostream& os, const Netlist& netlist);
void printPIs(std::ostream& os, const Netlist& netlist);
void printPOs(std::ostream& os, const Netlist& netlist);
void printFloatGates(std::ostream& os, const Netlist& netlist);
void printFecGroups(std::ostream& os, const SimState& sim);

void printGateInfo(std::ostream& os, const SimState& sim, const CirGate& gate);
void printFaninTree(std::ostream& os, const Netlist& netlist, const CirGate& gate, int level);
void printFanoutTree(std::ostream& os, const Netlist& netlist, const CirGate& gate, int level);

#endif // CIR_REPORT_H
