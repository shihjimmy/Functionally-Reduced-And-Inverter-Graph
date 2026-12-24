/****************************************************************************
  FileName     [ candidateClasses.cpp ]
  PackageName  [ core ]
  Synopsis     [ CandidateClasses: nodes that simulation cannot tell apart ]
****************************************************************************/

#include "candidateClasses.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace core {

CandidateClasses::CandidateClasses(std::size_t numNodes, Members all)
   : _classOf(numNodes, kNone), _phase(numNodes, 0)
{
   if (all.size() > 1) store(std::move(all));
}

void CandidateClasses::addClass(Members m)
{
   _phaseKnown = true;
   store(std::move(m));
}

// Puts a class into a free slot.
std::uint32_t CandidateClasses::store(Members m)
{
   std::uint32_t c = std::uint32_t(_classes.size());
   if (_emptySlots.empty()) _classes.emplace_back();
   else {
      c = _emptySlots.back();
      _emptySlots.pop_back();
   }
   for (Node n : m) _classOf[n] = c;
   ++_numClasses;
   _numMembers += m.size();
   _classes[c] = std::move(m);
   return c;
}

// A node on its own has nobody to be equal to.
void CandidateClasses::dropIfSmall(std::uint32_t c)
{
   Members& m = _classes[c];
   if (m.size() >= 2) return;
   for (Node n : m) _classOf[n] = kNone;
   --_numClasses;
   _numMembers -= m.size();
   m.clear();
   _emptySlots.push_back(c);
}

void CandidateClasses::openBlock(const PatternSim& sim)
{
   if (!_phaseKnown) {
      for (const Members& m : _classes)
         for (Node n : m) _phase[n] = char(sim.words(n)[0] & 1);
      _phaseKnown = true;
   }
   _open.clear();
   const std::size_t width = sim.width();
   for (std::uint32_t c = 0; c < _classes.size(); ++c) {
      const Members& m = _classes[c];
      if (m.empty()) continue;
      const Word* const first = sim.words(m[0]);
      const bool firstPhase = phase(m[0]);
      Word diff = 0;
      for (Node n : m) {
         const Word* const w = sim.words(n);
         const Word flip = maskOf(phase(n) != firstPhase);
         for (std::size_t k = 0; k < width; ++k) diff |= w[k] ^ first[k] ^ flip;
         if (diff != 0) break;
      }
      if (diff != 0) _open.push_back(c);
   }
}

void CandidateClasses::refine(const PatternSim& sim, std::size_t word)
{
   for (std::size_t i = 0, n = _open.size(); i < n; ++i)      // split() appends new classes
      if (!_classes[_open[i]].empty()) split(sim, word, _open[i]);
}

// Keeps the members that agree with the first one in class c and moves the
// others to new classes, one per distinct key.  O(1) expected per member.
void CandidateClasses::split(const PatternSim& sim, std::size_t word, std::uint32_t c)
{
   constexpr std::size_t kLinearSearch = 8;     // few keys: no hash table
   Members& m = _classes[c];
   const Word first = key(sim, m[0], word);
   std::unordered_map<Word, std::size_t> index;
   _keys.clear();
   std::size_t kept = 0;
   for (Node n : m) {
      const Word v = key(sim, n, word);
      if (v == first) { m[kept++] = n; continue; }
      std::size_t i = _keys.size();
      if (index.empty()) {
         for (std::size_t j = 0; j < _keys.size(); ++j)
            if (_keys[j] == v) { i = j; break; }
      }
      else if (const auto it = index.find(v); it != index.end()) i = it->second;
      if (i == _keys.size()) {
         _keys.push_back(v);
         if (_parts.size() < _keys.size()) _parts.emplace_back();
         if (!index.empty()) index.emplace(v, i);
         else if (_keys.size() > kLinearSearch)
            for (std::size_t j = 0; j < _keys.size(); ++j) index.emplace(_keys[j], j);
      }
      _parts[i].push_back(n);
   }
   if (kept == m.size()) return;
   _numMembers -= m.size() - kept;
   m.resize(kept);
   dropIfSmall(c);
   for (std::size_t i = 0; i < _keys.size(); ++i) {
      if (_parts[i].size() < 2) _classOf[_parts[i][0]] = kNone;
      else _open.push_back(store(Members(_parts[i])));
      _parts[i].clear();
   }
}

std::vector<Node> nodesToSimulate(const FlatAig& aig, const CandidateClasses& classes)
{
   std::vector<char> needed(aig.size(), 0);
   for (std::size_t c = 0; c < classes.numSlots(); ++c)
      for (Node n : classes.members(c)) needed[n] = 1;
   std::vector<Node> order;
   for (Node n = Node(aig.size()); n-- > 0; ) {
      if (!needed[n] || !aig.isAnd(n)) continue;
      needed[nodeOf(aig.in0(n))] = needed[nodeOf(aig.in1(n))] = 1;
      order.push_back(n);
   }
   std::reverse(order.begin(), order.end());
   return order;
}

} // namespace core
