/****************************************************************************
  FileName     [ simState.h ]
  PackageName  [ cir ]
  Synopsis     [ SimState: what simulation has found out about a netlist ]
****************************************************************************/

#ifndef CIR_SIM_STATE_H
#define CIR_SIM_STATE_H

#include <iosfwd>
#include <random>
#include <vector>

#include "candidateClasses.h"
#include "flatView.h"
#include "netlist.h"

// The last simulated value of every gate, and the FEC groups (functionally
// equivalent candidates: gates whose values have always been equal, or always
// opposite).
//
// A group lists literals (2 * gate ID + phase) in ascending ID order; the
// phase is relative to the first member, which is therefore never inverted.
class SimState
{
public:
   static constexpr unsigned kNoGroup = ~0u;

   core::Word value(unsigned id) const { return id < _value.size() ? _value[id] : 0; }
   const std::vector<IdList>& groups() const { return _groups; }
   unsigned groupOf(unsigned id) const { return id < _groupOf.size() ? _groupOf[id] : kNoGroup; }
   bool isInverted(unsigned id) const { return _inverted[id] != 0; }   // only if in a group

   // Random patterns until the groups stop changing.
   void simulateRandom(const Netlist& netlist, std::ostream* log);
   // One pattern ("0101...", first PI first) per white-space separated word.
   // Stops with an error message at the first bad pattern.
   void simulateFile(const Netlist& netlist, std::istream& patterns, std::ostream* log);

   void clearGroups();

private:
   class Run;                       // one simulation command (cirSim.cpp)

   void setGroups(const Netlist& netlist, const FlatView& view, const core::CandidateClasses& classes);

   std::vector<core::Word> _value;        // index: gate ID, as in the next two
   std::vector<unsigned>   _groupOf;
   std::vector<char>       _inverted;
   std::vector<IdList>     _groups;       // ascending by first member
   bool                    _haveGroups = false;   // a simulation has been done
   std::mt19937_64         _rng{5489u};   // fixed seed: results are repeatable
};

#endif // CIR_SIM_STATE_H
