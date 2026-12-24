/****************************************************************************
  FileName     [ satSweeper.h ]
  PackageName  [ core ]
  Synopsis     [ SatSweeper: find and prove all equal nodes of an AIG ]
****************************************************************************/

// One walk in topological order.  For node n, the fanins are first replaced
// by their proven representatives; then the cheapest test that decides wins:
//
//   1. structure    AND(a, 0), AND(a, a), or an AND with these fanins exists
//   2. exhaustive   few inputs: try every input combination (64 per word)
//   3. SAT          ConeSolver on the two cones
//
// Which node to compare with comes from simulation (CandidateClasses).  When
// two candidates turn out to differ, the input that shows it is simulated at
// once, together with 63 variations of it, so the same mistake is not made
// for other nodes.
//
// The replacement of fanins is what keeps the proofs small: the cones shrink
// as the walk goes on, because everything already proven equal is one node.

#ifndef CORE_SAT_SWEEPER_H
#define CORE_SAT_SWEEPER_H

#include <random>
#include <unordered_map>

#include "candidateClasses.h"
#include "coneSolver.h"
#include "flatAig.h"
#include "patternSim.h"

namespace core {

class SatSweeper
{
public:
   struct Stats {
      std::size_t byStructure = 0, byExhaustive = 0, bySat = 0;   // merges
      std::size_t counterExamples = 0, givenUp = 0;
   };

   // "neverTarget" nodes (undefined signals) are not used as replacements.
   explicit SatSweeper(const FlatAig& aig, std::vector<char> neverTarget = {});

   // For every node, the literal that can replace it: an earlier node proven
   // equal, or the node itself.
   std::vector<Lit> run();
   const Stats& stats() const { return _stats; }

private:
   enum class Verdict { Equal, Different, Unknown };

   void    initialSimulation();
   Lit     replacementOf(Lit l) const { return _rep[nodeOf(l)] ^ (l & 1); }
   Lit     findByStructure(Node n);
   Node    candidateFor(Node n) const;
   Verdict compare(Node n, Node r, bool inv);
   Verdict compareExhaustively(Node n, Node r, bool inv);
   Verdict compareBySat(Node n, Node r, bool inv);
   ConeSolver::Result ask(Lit a, Lit b, bool two);
   void    collectCones(Node a, Node b);
   void    learnFromCounterExample(Node current);
   void    dropFinished(Node current);

   struct FaninHash {
      std::size_t operator()(std::uint64_t k) const {
         k *= 0x9E3779B97F4A7C15ULL;
         return std::size_t(k ^ (k >> 32));
      }
   };

   const FlatAig&     _aig;
   std::vector<char>  _neverTarget;
   std::mt19937_64    _rng;
   bool               _allPatternsTried = false;   // the classes are exact

   std::vector<Lit>   _rep;                        // proven replacement
   std::vector<Lit>   _fanin0, _fanin1;            // fanins after replacement
   std::unordered_map<std::uint64_t, Node, FaninHash> _byFanins;

   PatternSim         _sim;                        // one word per node
   CandidateClasses   _classes;
   std::vector<Node>  _simOrder;                   // nodes whose value still matters

   // The cones of the current comparison.
   std::vector<Node>  _cone, _support, _stack;     // AND nodes (fanins first), inputs
   std::vector<std::uint32_t> _seen;
   std::uint32_t      _stamp = 0;
   std::vector<char>  _counterExample;             // value per _support entry
   std::vector<Word>  _table;                      // exhaustive: words per cone node
   std::vector<std::uint32_t> _tableRow;

   ConeSolver         _solver;
   std::vector<ConeSolver::Var> _var;              // node -> variable
   std::vector<Node>  _haveVar;

   Stats              _stats;
};

} // namespace core

#endif // CORE_SAT_SWEEPER_H
