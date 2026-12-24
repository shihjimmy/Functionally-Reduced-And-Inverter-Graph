/****************************************************************************
  FileName     [ aagReader.h ]
  PackageName  [ cir ]
  Synopsis     [ Reading an ASCII AIGER file ]
****************************************************************************/

#ifndef CIR_AAG_READER_H
#define CIR_AAG_READER_H

#include <memory>
#include <string_view>

#include "netlist.h"

// Builds a netlist from the text of an .aag file.  Prints the error message
// of the specification and returns nullptr if the text is not correct.
[[nodiscard]] std::unique_ptr<Netlist> readAag(std::string_view text);

#endif // CIR_AAG_READER_H
