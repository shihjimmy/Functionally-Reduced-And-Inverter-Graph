/****************************************************************************
  FileName     [ cirMgr.cpp ]
  PackageName  [ cir ]
  Synopsis     [ CirMgr: one circuit, as the commands see it ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include "cirMgr.h"

#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
#include <utility>

#include "aagReader.h"
#include "cirOpt.h"

CirMgr::CirMgr(std::unique_ptr<Netlist> netlist, std::string name, std::string text)
   : _netlist(std::move(netlist)), _sourceName(std::move(name)), _sourceText(std::move(text)) {}

std::unique_ptr<CirMgr> CirMgr::fromFile(const std::string& fileName)
{
   std::ifstream file(fileName);
   if (!file) {
      std::cerr << "Cannot open design \"" << fileName << "\"!!" << std::endl;
      return nullptr;
   }
   std::ostringstream text;
   text << file.rdbuf();
   std::string source = text.str();
   std::unique_ptr<Netlist> netlist = readAag(source);
   if (!netlist) return nullptr;
   // Not make_unique: the constructor is private.
   return std::unique_ptr<CirMgr>(new CirMgr(std::move(netlist), fileName, std::move(source)));
}

//----------------------------------------------------------------------
//    The order of the steps
//----------------------------------------------------------------------
std::optional<std::string_view> CirMgr::whyNot(CirStep next) const
{
   constexpr std::string_view simulated = "Error: circuit has been simulated!! Do \"CIRFraig\" first!!";
   switch (next) {
      case CirStep::Optimize:
         if (_lastStep == CirStep::Simulate) return simulated;
         break;
      case CirStep::Strash:
         if (_lastStep == CirStep::Strash) return "Error: circuit has been strashed!!";
         if (_lastStep == CirStep::Simulate) return simulated;
         break;
      case CirStep::Fraig:
         if (_lastStep != CirStep::Simulate) return "Error: circuit is not yet simulated!!";
         break;
      case CirStep::Read:
      case CirStep::Simulate:
         break;
   }
   return std::nullopt;
}

const char* CirMgr::stageName() const
{
   switch (_lastStep) {
      case CirStep::Read:     return "READ";
      case CirStep::Optimize: return "OPT";
      case CirStep::Strash:   return "STRASH";
      case CirStep::Simulate: return "SIMULATE";
      case CirStep::Fraig:    return "FRAIG";
   }
   return "?";
}

void CirMgr::begin(CirStep step)
{
   assert(!whyNot(step));
   _lastStep = step;
}

//----------------------------------------------------------------------
//    The steps
//----------------------------------------------------------------------
void CirMgr::sweep()    { ::sweep(*_netlist); }
void CirMgr::optimize() { begin(CirStep::Optimize); ::optimize(*_netlist); }
void CirMgr::strash()   { begin(CirStep::Strash);   ::strash(*_netlist); }

void CirMgr::simulateRandom(std::ostream* log)
{
   begin(CirStep::Simulate);
   _sim.simulateRandom(*_netlist, log);
}

void CirMgr::simulateFile(std::istream& patterns, std::ostream* log)
{
   begin(CirStep::Simulate);
   _sim.simulateFile(*_netlist, patterns, log);
}

void CirMgr::fraig()
{
   begin(CirStep::Fraig);
   ::fraig(*_netlist);
   _sim.clearGroups();
}
