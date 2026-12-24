/****************************************************************************
  FileName     [ cirMgr.h ]
  PackageName  [ cir ]
  Synopsis     [ CirMgr: one circuit, as the commands see it ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#ifndef CIR_MGR_H
#define CIR_MGR_H

#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "netlist.h"
#include "simState.h"

// The steps of the specification's flow.
enum class CirStep : unsigned char { Read, Optimize, Strash, Simulate, Fraig };

// Puts the parts together: the netlist, what simulation knows about it, and
// the rules about the order of the steps.  It has no algorithm of its own;
// those are in aagReader, cirOpt, cirSim and cirFraig.
class CirMgr
{
public:
   // Reads an .aag file.  Prints the reason and returns nullptr on an error.
   [[nodiscard]] static std::unique_ptr<CirMgr> fromFile(const std::string& fileName);

   const Netlist&  netlist() const { return *_netlist; }
   const SimState& sim() const     { return _sim; }

   // The file as it was when it was read; CIRVerify compares with it.
   const std::string& sourceName() const { return _sourceName; }
   const std::string& sourceText() const { return _sourceText; }

   // Why "next" may not be done now (the message to print), or nothing.
   // Every step below that has a rule asserts it.
   [[nodiscard]] std::optional<std::string_view> whyNot(CirStep next) const;
   const char* stageName() const;        // "READ", "OPT", ... (for the GUI)

   void sweep();                         // allowed at any time, not a step
   void optimize();
   void strash();
   void simulateRandom(std::ostream* log = nullptr);
   void simulateFile(std::istream& patterns, std::ostream* log = nullptr);
   void fraig();

private:
   CirMgr(std::unique_ptr<Netlist> netlist, std::string name, std::string text);
   void begin(CirStep step);

   std::unique_ptr<Netlist> _netlist;    // never null
   SimState                 _sim;
   CirStep                  _lastStep = CirStep::Read;
   std::string              _sourceName, _sourceText;
};

#endif // CIR_MGR_H
