/****************************************************************************
  FileName     [ satSweeper.cpp ]
  PackageName  [ core ]
  Synopsis     [ SatSweeper: find and prove all equal nodes of an AIG ]
****************************************************************************/

#include "satSweeper.h"

#include <algorithm>
#include <utility>

namespace core {

namespace {

constexpr std::size_t kBlockWords     = 8;       // words simulated in one walk
constexpr std::size_t kInitialWords   = 64;      // 4096 random patterns
constexpr std::size_t kMaxExhaustive  = 12;      // 2^12 patterns = 64 words
constexpr std::size_t kMaxTableWords  = 40000;   // above this, SAT is cheaper
constexpr std::size_t kMaxSolverVars  = 2000;    // then start with an empty solver
constexpr std::uint64_t kConflictLimit = 200000; // per question
constexpr std::size_t kDropInterval   = 32;      // counter-examples
constexpr ConeSolver::Var kNoVar      = ~ConeSolver::Var(0);

// Word k of input i when all input combinations are listed in order: input 0
// changes with every pattern, input 1 with every second one, and so on.
Word enumerationWord(std::size_t i, std::size_t k)
{
   static constexpr Word kWithinWord[6] = {
      0xAAAAAAAAAAAAAAAAULL, 0xCCCCCCCCCCCCCCCCULL, 0xF0F0F0F0F0F0F0F0ULL,
      0xFF00FF00FF00FF00ULL, 0xFFFF0000FFFF0000ULL, 0xFFFFFFFF00000000ULL };
   return i < 6 ? kWithinWord[i] : maskOf((k >> (i - 6)) & 1);
}

unsigned lowestBit(Word w)
{
   unsigned b = 0;
   while (!((w >> b) & 1)) ++b;
   return b;
}

std::vector<Node> candidateNodes(const FlatAig& aig, const std::vector<char>& exclude)
{
   std::vector<Node> all;
   all.reserve(aig.size());
   for (Node n = 0; n < aig.size(); ++n)
      if (exclude.empty() || !exclude[n]) all.push_back(n);
   return all;
}

} // namespace

SatSweeper::SatSweeper(const FlatAig& aig, std::vector<char> neverTarget)
   : _aig(aig), _neverTarget(std::move(neverTarget)), _rng(0x5EED),
     _rep(aig.size()), _fanin0(aig.size(), kNoLit), _fanin1(aig.size(), kNoLit),
     _sim(aig, 1), _classes(aig.size(), candidateNodes(aig, _neverTarget)),
     _seen(aig.size(), 0), _tableRow(aig.size(), 0), _var(aig.size(), kNoVar)
{
   _byFanins.reserve(aig.size());
}

std::vector<Lit> SatSweeper::run()
{
   initialSimulation();
   for (Node n = 0; n < _aig.size(); ++n) {
      _rep[n] = makeLit(n);
      if (!_aig.isAnd(n)) continue;

      if (const Lit same = findByStructure(n); same != kNoLit) {
         _rep[n] = same;
         ++_stats.byStructure;
         continue;
      }
      // Different: the counter-example has moved n to another class, which
      // may offer another candidate.
      for (Node r; (r = candidateFor(n)) != n; ) {
         const bool inv = _classes.phase(n) != _classes.phase(r);
         const Verdict v = compare(n, r, inv);
         if (v == Verdict::Equal) _rep[n] = makeLit(r, inv);
         if (v == Verdict::Unknown) ++_stats.givenUp;
         if (v != Verdict::Different) break;
         learnFromCounterExample(n);
      }
   }
   return _rep;
}

//--------------------------------------------------------------------------
//   Candidates from simulation
//--------------------------------------------------------------------------
void SatSweeper::initialSimulation()
{
   const std::vector<Node>& inputs = _aig.inputs();
   _allPatternsTried = inputs.size() <= kMaxExhaustive;
   const std::size_t numWords = _allPatternsTried
      ? std::size_t(1) << (inputs.size() > 6 ? inputs.size() - 6 : 0) : kInitialWords;

   PatternSim sim(_aig, kBlockWords);
   for (std::size_t done = 0; done < numWords; done += kBlockWords) {
      for (std::size_t i = 0; i < inputs.size(); ++i)
         for (std::size_t k = 0; k < kBlockWords; ++k)
            sim.words(inputs[i])[k] = _allPatternsTried ? enumerationWord(i, done + k) : _rng();
      sim.run();
      _classes.refineAll(sim);
   }
   for (Node n = 0; n < _aig.size(); ++n) *_sim.words(n) = sim.words(n)[0];
   dropFinished(0);
}

// The first member of n's class that stands for itself.  Everything before n
// is settled, so this is the only node n has to be compared with.
Node SatSweeper::candidateFor(Node n) const
{
   const std::uint32_t c = _classes.classOf(n);
   if (c == CandidateClasses::kNone) return n;
   for (Node m : _classes.members(c)) {
      if (m >= n) break;
      if (_rep[m] == makeLit(m)) return m;
   }
   return n;
}

// _support / _counterExample is an input that tells two nodes apart.  Bit 0
// of the new pattern word is that input; every other bit has one more input
// flipped.  Inputs outside the cones are random.
void SatSweeper::learnFromCounterExample(Node current)
{
   for (Node n : _aig.inputs()) *_sim.words(n) = _rng();
   const std::size_t s = _support.size();
   for (std::size_t i = 0; i < s; ++i) *_sim.words(_support[i]) = maskOf(_counterExample[i]);
   for (std::size_t bit = 1; bit < 64 && s > 0; ++bit) {
      const std::size_t i = s < 64 ? bit - 1 : std::size_t(_rng() % s);
      if (i < s) *_sim.words(_support[i]) ^= Word(1) << bit;
   }
   _sim.run(_simOrder);
   _classes.refineAll(_sim);
   if (++_stats.counterExamples % kDropInterval == 0) dropFinished(current);
}

void SatSweeper::dropFinished(Node current)
{
   _classes.prune(current, [this](Node n) { return _rep[n] != makeLit(n); });
   _simOrder = nodesToSimulate(_aig, _classes);
}

//--------------------------------------------------------------------------
//   Proofs
//--------------------------------------------------------------------------
// Also records the fanins of n after replacement.
Lit SatSweeper::findByStructure(Node n)
{
   Lit a = replacementOf(_aig.in0(n)), b = replacementOf(_aig.in1(n));
   if (a > b) std::swap(a, b);
   _fanin0[n] = a;
   _fanin1[n] = b;
   if (a == kFalse || a == (b ^ 1)) return kFalse;      // 0 & b,  !b & b
   if (a == kTrue  || a == b)       return b;           // 1 & b,   b & b
   const auto [it, isNew] = _byFanins.try_emplace((std::uint64_t(a) << 32) | b, n);
   return isNew ? kNoLit : _rep[it->second];
}

SatSweeper::Verdict SatSweeper::compare(Node n, Node r, bool inv)
{
   if (_allPatternsTried) { ++_stats.byExhaustive; return Verdict::Equal; }
   collectCones(n, r);
   const std::size_t s = _support.size();
   const std::size_t words = std::size_t(1) << (s > 6 ? std::min(s, kMaxExhaustive) - 6 : 0);
   const bool small = s <= kMaxExhaustive && words * _cone.size() <= kMaxTableWords;
   return small ? compareExhaustively(n, r, inv) : compareBySat(n, r, inv);
}

// Fills _cone and _support with the fanin cones of a and b, over the
// replaced fanins.  Iterative: circuits can be deep.
void SatSweeper::collectCones(Node a, Node b)
{
   ++_stamp;
   _cone.clear();
   _support.clear();
   for (Node root : { a, b }) {
      _stack.push_back(root);
      while (!_stack.empty()) {
         const Node n = _stack.back();
         if (_seen[n] == _stamp) { _stack.pop_back(); continue; }
         if (!_aig.isAnd(n)) {
            if (n != 0) _support.push_back(n);
         }
         else {
            const Node x = nodeOf(_fanin0[n]), y = nodeOf(_fanin1[n]);
            const bool ready = _seen[x] == _stamp && _seen[y] == _stamp;
            if (_seen[x] != _stamp) _stack.push_back(x);
            if (_seen[y] != _stamp) _stack.push_back(y);
            if (!ready) continue;
            _cone.push_back(n);
         }
         _seen[n] = _stamp;
         _stack.pop_back();
      }
   }
   _counterExample.assign(_support.size(), 0);
}

// Computes both nodes for all 2^s combinations of their s inputs.
SatSweeper::Verdict SatSweeper::compareExhaustively(Node n, Node r, bool inv)
{
   const std::size_t s = _support.size(), w = std::size_t(1) << (s > 6 ? s - 6 : 0);
   _table.resize((1 + s + _cone.size()) * w);
   std::fill_n(_table.begin(), w, 0);
   _tableRow[0] = 0;
   std::uint32_t row = 1;
   for (std::size_t i = 0; i < s; ++i, ++row) {
      _tableRow[_support[i]] = row;
      for (std::size_t k = 0; k < w; ++k) _table[row * w + k] = enumerationWord(i, k);
   }
   for (Node c : _cone) {
      const Lit a = _fanin0[c], b = _fanin1[c];
      const Word* const x = &_table[_tableRow[nodeOf(a)] * w];
      const Word* const y = &_table[_tableRow[nodeOf(b)] * w];
      Word* const out = &_table[row * w];
      const Word mx = maskOf(isInverted(a)), my = maskOf(isInverted(b));
      for (std::size_t k = 0; k < w; ++k) out[k] = (x[k] ^ mx) & (y[k] ^ my);
      _tableRow[c] = row++;
   }
   for (std::size_t k = 0; k < w; ++k) {
      const Word diff = _table[_tableRow[n] * w + k] ^ _table[_tableRow[r] * w + k] ^ maskOf(inv);
      if (diff == 0) continue;
      const unsigned bit = lowestBit(diff);
      for (std::size_t i = 0; i < s; ++i)
         _counterExample[i] = char((enumerationWord(i, k) >> bit) & 1);
      return Verdict::Different;
   }
   ++_stats.byExhaustive;
   return Verdict::Equal;
}

// n == r ^ inv is two questions: can n be 1 while r ^ inv is 0, and the
// other way round?  Each "no" is a clause that later proofs can use.
SatSweeper::Verdict SatSweeper::compareBySat(Node n, Node r, bool inv)
{
   if (_solver.numVars() > kMaxSolverVars) {            // a small solver is a fast solver
      _solver.reset();
      for (Node x : _haveVar) _var[x] = kNoVar;
      _haveVar.clear();
   }
   const auto needVar = [this](Node x) {
      if (_var[x] != kNoVar) return false;
      _var[x] = _solver.newVar();
      _haveVar.push_back(x);
      _solver.setPhase(_var[x], *_sim.words(x) & 1);
      return true;
   };
   const auto satLit = [this](Lit l) { return makeLit(_var[nodeOf(l)], isInverted(l)); };
   for (Node x : _support) needVar(x);
   for (Node x : _cone)
      if (needVar(x)) _solver.addAnd(satLit(makeLit(x)), satLit(_fanin0[x]), satLit(_fanin1[x]));

   _solver.openScope();
   for (Node x : _cone)    _solver.addToScope(_var[x]);
   for (Node x : _support) _solver.addToScope(_var[x]);

   const Lit ln = satLit(makeLit(n));
   ConeSolver::Result res;
   if (r == 0) {                                        // is n constant?
      res = ask(ln ^ inv, ln ^ inv, false);
      if (res == ConeSolver::Result::Unsat) _solver.addUnit(ln ^ inv ^ 1);
   }
   else {
      const Lit lr = satLit(makeLit(r, inv));
      res = ask(ln, lr ^ 1, true);
      if (res == ConeSolver::Result::Unsat) {
         _solver.addBinary(ln ^ 1, lr);
         res = ask(ln ^ 1, lr, true);
         if (res == ConeSolver::Result::Unsat) _solver.addBinary(ln, lr ^ 1);
      }
   }
   if (res == ConeSolver::Result::Sat)     return Verdict::Different;
   if (res == ConeSolver::Result::Unknown) return Verdict::Unknown;
   ++_stats.bySat;
   return Verdict::Equal;
}

// Can a and b (if "two") both be true?  Keeps the input values if so.
ConeSolver::Result SatSweeper::ask(Lit a, Lit b, bool two)
{
   const ConeSolver::Result res = two ? _solver.solve(a, b, kConflictLimit)
                                      : _solver.solve(a, kConflictLimit);
   if (res == ConeSolver::Result::Sat)
      for (std::size_t i = 0; i < _support.size(); ++i)
         _counterExample[i] = _solver.modelValue(_var[_support[i]]);
   return res;
}

} // namespace core
