/****************************************************************************
  FileName     [ candidateClasses.h ]
  PackageName  [ core ]
  Synopsis     [ CandidateClasses: nodes that simulation cannot tell apart ]
****************************************************************************/

#ifndef CORE_CANDIDATE_CLASSES_H
#define CORE_CANDIDATE_CLASSES_H

#include "patternSim.h"

namespace core {

// A partition of nodes.  Two nodes are in the same class if they agreed, up
// to a fixed inversion, on every pattern seen so far.  Equal nodes can never
// be separated, so equal nodes are always in the same class; the reverse is
// not true, which is why a proof is still needed.
//
// "Up to a FIXED inversion": the phase of a node is its value under the very
// first pattern and never changes.  Deciding "v or ~v" again for every word
// would keep a pair together that was equal before and is inverted now.
class CandidateClasses
{
public:
   using Members = std::vector<Node>;          // ascending

   // Starts with one class: these nodes (ascending), nothing known yet.
   CandidateClasses(std::size_t numNodes, Members all);

   // Splits the classes by the simulated values.  First open the block, then
   // refine by its words in order (all of them, or stop early).  Opening finds
   // the classes that some word of the block splits; usually they are few, and
   // only those are looked at again.
   void openBlock(const PatternSim& sim);
   void refine(const PatternSim& sim, std::size_t word);
   void refineAll(const PatternSim& sim) {
      openBlock(sim);
      for (std::size_t k = 0; k < sim.width(); ++k) refine(sim, k);
   }

   // Classes have numbers below numSlots(); a slot may be empty.  Otherwise a
   // class has at least two members.
   std::size_t numSlots() const { return _classes.size(); }
   const Members& members(std::size_t c) const { return _classes[c]; }
   std::size_t numClasses() const { return _numClasses; }
   std::size_t numMembers() const { return _numMembers; }     // in all classes

   static constexpr std::uint32_t kNone = ~std::uint32_t(0);
   std::uint32_t classOf(Node n) const { return _classOf[n]; }
   bool phase(Node n) const { return _phase[n] != 0; }
   void setPhase(Node n, bool p) { _phase[n] = p; }

   // Adds a known class (used to continue from earlier groups).
   void addClass(Members m);
   // For a walk in ascending order that has reached "current": forgets merged
   // nodes, and classes that no later node belongs to.
   template <class IsMerged> void prune(Node current, IsMerged isMerged);

private:
   Word key(const PatternSim& sim, Node n, std::size_t k) const {
      return sim.words(n)[k] ^ maskOf(phase(n)); }
   std::uint32_t store(Members m);
   void dropIfSmall(std::uint32_t c);
   void split(const PatternSim& sim, std::size_t word, std::uint32_t c);

   std::vector<Members>       _classes;
   std::vector<std::uint32_t> _emptySlots;
   std::vector<std::uint32_t> _open;           // classes this block may still split
   std::vector<std::uint32_t> _classOf;
   std::vector<char>          _phase;
   std::size_t                _numClasses = 0, _numMembers = 0;
   bool                       _phaseKnown = false;
   std::vector<Word>          _keys;           // scratch of split()
   std::vector<Members>       _parts;          // scratch of split()
};

template <class IsMerged>
void CandidateClasses::prune(Node current, IsMerged isMerged)
{
   for (std::uint32_t c = 0; c < _classes.size(); ++c) {
      Members& m = _classes[c];
      if (m.empty()) continue;
      const bool settled = m.back() < current;
      std::size_t kept = 0;
      for (Node n : m) {
         if (settled || (n < current && isMerged(n))) _classOf[n] = kNone;
         else m[kept++] = n;
      }
      _numMembers -= m.size() - kept;
      m.resize(kept);
      dropIfSmall(c);
   }
}

// The AND nodes that some class depends on, in topological order: the only
// ones whose values can still split a class.
std::vector<Node> nodesToSimulate(const FlatAig& aig, const CandidateClasses& classes);

} // namespace core

#endif // CORE_CANDIDATE_CLASSES_H
