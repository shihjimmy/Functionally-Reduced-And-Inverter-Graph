/****************************************************************************
  FileName     [ flatAig.h ]
  PackageName  [ core ]
  Synopsis     [ FlatAig: an AIG as plain arrays, for the algorithms ]
****************************************************************************/

// The netlist (class Netlist) is a graph of gate objects: convenient to edit
// and to report on, but slow to walk, because every step follows a pointer to
// somewhere else in memory.  The heavy algorithms (simulation, SAT sweeping)
// only read the structure, millions of times.  They work on this copy: two
// arrays of fanin literals, in topological order.
//
//   node 0             constant 0
//   other nodes        inputs, or AND gates whose fanins have smaller numbers
//   literal            2 * node + (1 if inverted)

#ifndef CORE_FLAT_AIG_H
#define CORE_FLAT_AIG_H

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace core {

using Node = std::uint32_t;
using Lit  = std::uint32_t;
using Word = std::uint64_t;          // 64 simulation patterns, one per bit

constexpr Lit  kNoLit  = ~Lit(0);
constexpr Lit  kFalse  = 0;          // the literals of node 0
constexpr Lit  kTrue   = 1;

constexpr Lit  makeLit(Node n, bool inv = false) { return 2 * n + (inv ? 1 : 0); }
constexpr Node nodeOf(Lit l)     { return l >> 1; }
constexpr bool isInverted(Lit l) { return (l & 1) != 0; }
// All ones if "inv", else all zeros: x ^ maskOf(inv) inverts x without a branch.
constexpr Word maskOf(bool inv)  { return Word(0) - Word(inv); }

class FlatAig
{
public:
   FlatAig() { addNode(kNoLit, kNoLit); }      // the constant

   void reserve(std::size_t n) { _in0.reserve(n); _in1.reserve(n); }

   Node addInput() {
      const Node n = addNode(kNoLit, kNoLit);
      _inputs.push_back(n);
      return n;
   }
   Node addAnd(Lit a, Lit b) {
      assert(nodeOf(a) < size() && nodeOf(b) < size());
      return addNode(a, b);
   }

   std::size_t size() const { return _in0.size(); }
   bool isAnd(Node n) const { return _in0[n] != kNoLit; }
   Lit  in0(Node n) const   { return _in0[n]; }
   Lit  in1(Node n) const   { return _in1[n]; }
   const std::vector<Node>& inputs() const { return _inputs; }

private:
   Node addNode(Lit a, Lit b) {
      _in0.push_back(a);
      _in1.push_back(b);
      return Node(_in0.size() - 1);
   }

   std::vector<Lit>  _in0, _in1;     // kNoLit for the constant and the inputs
   std::vector<Node> _inputs;
};

} // namespace core

#endif // CORE_FLAT_AIG_H
