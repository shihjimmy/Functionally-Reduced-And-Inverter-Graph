/****************************************************************************
  FileName     [ patternSim.h ]
  PackageName  [ core ]
  Synopsis     [ PatternSim: bit-parallel simulation of a FlatAig ]
****************************************************************************/

#ifndef CORE_PATTERN_SIM_H
#define CORE_PATTERN_SIM_H

#include "flatAig.h"

namespace core {

// Every node has "width" consecutive words, so one walk over the AIG
// evaluates 64 * width patterns and reads memory front to back.
class PatternSim
{
public:
   PatternSim(const FlatAig& aig, std::size_t width);

   std::size_t width() const { return _width; }

   Word*       words(Node n)       { return &_value[n * _width]; }
   const Word* words(Node n) const { return &_value[n * _width]; }

   // Set the words of every input first, then run.
   void run();                                    // all nodes
   void run(const std::vector<Node>& order);      // only these AND nodes, in this order

private:
   const FlatAig&    _aig;
   std::size_t       _width;
   std::vector<Word> _value;
};

} // namespace core

#endif // CORE_PATTERN_SIM_H
