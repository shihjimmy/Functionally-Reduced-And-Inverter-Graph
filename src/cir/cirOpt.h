/****************************************************************************
  FileName     [ cirOpt.h ]
  PackageName  [ cir ]
  Synopsis     [ The commands that make a netlist smaller ]
****************************************************************************/

#ifndef CIR_OPT_H
#define CIR_OPT_H

#include "netlist.h"

// None of these changes what the POs compute.
void sweep(Netlist& netlist);       // remove gates no PO depends on
void optimize(Netlist& netlist);    // constants and trivial ANDs
void strash(Netlist& netlist);      // merge ANDs with the same fanins
void fraig(Netlist& netlist);       // merge ANDs with the same function

#endif // CIR_OPT_H
