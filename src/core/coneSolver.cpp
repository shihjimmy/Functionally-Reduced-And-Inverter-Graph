/****************************************************************************
  FileName     [ coneSolver.cpp ]
  PackageName  [ core ]
  Synopsis     [ ConeSolver: incremental SAT solver for small cones ]
****************************************************************************/

#include "coneSolver.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace core {

namespace {

constexpr double        kActivityDecay  = 0.95;
constexpr double        kActivityLimit  = 1e100;
constexpr std::uint64_t kRestartUnit    = 64;      // conflicts
constexpr std::size_t   kMaxLearnts     = 4000;
constexpr std::uint32_t kDeleted        = ~std::uint32_t(0);   // activity of a clause to remove

// Luby sequence 1 1 2 1 1 2 4 ... (i = 0, 1, 2, ...)
std::uint64_t luby(std::uint64_t i)
{
   std::uint64_t size = 1, seq = 0;
   while (size < i + 1) { size = 2 * size + 1; ++seq; }
   while (size - 1 != i) { size = (size - 1) / 2; --seq; i %= size; }
   return std::uint64_t(1) << seq;
}

} // namespace

//--------------------------------------------------------------------------
//   Building the formula
//--------------------------------------------------------------------------
void ConeSolver::reset()
{
   for (std::size_t l = 0; l < _value.size(); ++l) { _binary[l].clear(); _watches[l].clear(); }
   _value.clear(); _level.clear(); _reason.clear(); _activity.clear();
   _phase.clear(); _seen.clear(); _inScope.clear(); _heapPos.clear();
   _arena.clear(); _learnts.clear(); _trail.clear(); _levelStart.clear();
   _heap.clear(); _scope.clear();
   _propagated = 0;
   _bumpBy = 1;
   _contradiction = false;
}

ConeSolver::Var ConeSolver::newVar()
{
   const Var v = Var(_level.size());
   _value.push_back(0); _value.push_back(0);
   _level.push_back(0);
   _reason.push_back({ Reason::None, 0 });
   _activity.push_back(0);
   _phase.push_back(0); _seen.push_back(0); _inScope.push_back(0);
   _heapPos.push_back(-1);
   if (_binary.size() < _value.size()) { _binary.resize(_value.size()); _watches.resize(_value.size()); }
   return v;
}

// Clauses are added at level 0, where every value is final: a true literal
// makes the clause useless, a false one can be left out.
void ConeSolver::addUnit(Lit a)
{
   backtrack(0);
   if (_value[a] > 0) return;
   if (_value[a] < 0) { _contradiction = true; return; }
   assign(a, { Reason::None, 0 });
   Reason conflict;
   if (!propagate(conflict)) _contradiction = true;
}

void ConeSolver::addBinary(Lit a, Lit b)
{
   backtrack(0);
   if (_value[a] > 0 || _value[b] > 0) return;
   if (_value[a] < 0) { addUnit(b); return; }
   if (_value[b] < 0) { addUnit(a); return; }
   _binary[a ^ 1].push_back(b);
   _binary[b ^ 1].push_back(a);
}

void ConeSolver::addTernary(Lit a, Lit b, Lit c)
{
   backtrack(0);
   if (_value[a] > 0 || _value[b] > 0 || _value[c] > 0) return;
   if (_value[a] < 0) { addBinary(b, c); return; }
   if (_value[b] < 0) { addBinary(a, c); return; }
   if (_value[c] < 0) { addBinary(a, b); return; }
   const Lit lits[3] = { a, b, c };
   addClause(lits, 3, false);
}

ConeSolver::ClauseRef ConeSolver::addClause(const Lit* lits, std::size_t n, bool learnt)
{
   const ClauseRef c = ClauseRef(_arena.size());
   _arena.push_back(std::uint32_t(n * 2 + learnt));
   _arena.push_back(0);
   _arena.insert(_arena.end(), lits, lits + n);
   _watches[lits[0] ^ 1].push_back({ c, lits[1] });
   _watches[lits[1] ^ 1].push_back({ c, lits[0] });
   if (learnt) _learnts.push_back(c);
   return c;
}

//--------------------------------------------------------------------------
//   Scope
//--------------------------------------------------------------------------
void ConeSolver::openScope()
{
   backtrack(0);
   for (Var v : _scope) { _inScope[v] = 0; _heapPos[v] = -1; }
   _scope.clear();
   _heap.clear();
}

void ConeSolver::addToScope(Var v)
{
   if (_inScope[v]) return;
   _inScope[v] = 1;
   _scope.push_back(v);
   if (_value[2 * v] == 0) heapInsert(v);
}

//--------------------------------------------------------------------------
//   Search
//--------------------------------------------------------------------------
ConeSolver::Result ConeSolver::solve(Lit a, std::uint64_t conflictLimit)
{
   return search(&a, 1, conflictLimit);
}

ConeSolver::Result ConeSolver::solve(Lit a, Lit b, std::uint64_t conflictLimit)
{
   const Lit both[2] = { a, b };
   return search(both, 2, conflictLimit);
}

ConeSolver::Result
ConeSolver::search(const Lit* assumptions, std::size_t numAssumptions, std::uint64_t conflictLimit)
{
   if (_contradiction) return Result::Unsat;
   backtrack(0);
   if (_learnts.size() > kMaxLearnts) dropWeakClauses();

   std::uint64_t conflicts = 0, restarts = 0;
   std::uint64_t nextRestart = kRestartUnit * luby(restarts);
   for (;;) {
      Reason conflict;
      if (!propagate(conflict)) {
         ++_numConflicts;
         ++conflicts;
         if (level() == 0) { _contradiction = true; return Result::Unsat; }
         backtrack(analyze(conflict));
         addLearnt();
         _bumpBy /= kActivityDecay;
         if (_bumpBy > kActivityLimit) {
            for (double& x : _activity) x /= kActivityLimit;
            _bumpBy /= kActivityLimit;
         }
         continue;
      }
      if (conflicts >= conflictLimit) return Result::Unknown;
      if (conflicts >= nextRestart) {
         nextRestart = conflicts + kRestartUnit * luby(++restarts);
         backtrack(std::min(level(), numAssumptions));
      }

      // The first decisions are the assumptions, one level each.
      Lit next = kNoLit;
      while (level() < numAssumptions && next == kNoLit) {
         const Lit a = assumptions[level()];
         if (_value[a] < 0) return Result::Unsat;        // the formula implies !a
         if (_value[a] > 0) _levelStart.push_back(_trail.size());   // already true: empty level
         else next = a;
      }
      while (next == kNoLit) {
         if (_heap.empty()) return Result::Sat;          // the whole scope has values
         const Var v = heapPop();
         if (_value[2 * v] == 0) next = 2 * v + !_phase[v];
      }
      _levelStart.push_back(_trail.size());
      assign(next, { Reason::None, 0 });
   }
}

void ConeSolver::assign(Lit l, Reason why)
{
   _value[l] = 1;
   _value[l ^ 1] = -1;
   _level[l >> 1] = std::uint32_t(level());
   _reason[l >> 1] = why;
   _trail.push_back(l);
}

void ConeSolver::backtrack(std::size_t toLevel)
{
   if (level() <= toLevel) return;
   const std::size_t start = _levelStart[toLevel];
   for (std::size_t i = _trail.size(); i-- > start; ) {
      const Lit l = _trail[i];
      const Var v = l >> 1;
      _value[l] = _value[l ^ 1] = 0;
      _phase[v] = !(l & 1);
      if (_inScope[v] && _heapPos[v] < 0) heapInsert(v);
   }
   _trail.resize(start);
   _propagated = start;
   _levelStart.resize(toLevel);
}

// Follows all consequences of the assigned literals.
bool ConeSolver::propagate(Reason& conflict)
{
   while (_propagated < _trail.size()) {
      const Lit p = _trail[_propagated++];
      const Lit notP = p ^ 1;

      for (Lit q : _binary[p]) {                          // clause (!p or q)
         if (_value[q] > 0) continue;
         if (_value[q] < 0) {
            _binaryConflict = { q, notP };
            conflict = { Reason::Binary, 0 };
            return false;
         }
         assign(q, { Reason::Binary, notP });
      }

      std::vector<Watch>& watches = _watches[p];
      const std::size_t n = watches.size();
      std::size_t kept = 0;
      for (std::size_t i = 0; i < n; ++i) {
         const Watch w = watches[i];
         if (_value[w.blocker] > 0) { watches[kept++] = w; continue; }
         std::uint32_t* const c = &_arena[w.clause];
         Lit* const lits = c + kHeader;
         if (lits[0] == notP) std::swap(lits[0], lits[1]);   // the false one goes to [1]
         const Lit other = lits[0];
         if (_value[other] > 0) { watches[kept++] = { w.clause, other }; continue; }

         const std::size_t size = c[0] >> 1;
         std::size_t k = 2;
         while (k < size && _value[lits[k]] < 0) ++k;
         if (k < size) {                                  // watch another literal instead
            std::swap(lits[1], lits[k]);
            _watches[lits[1] ^ 1].push_back({ w.clause, other });
            continue;
         }
         watches[kept++] = { w.clause, other };
         if (_value[other] < 0) {                         // every literal is false
            for (++i; i < n; ++i) watches[kept++] = watches[i];
            watches.resize(kept);
            conflict = { Reason::Long, w.clause };
            return false;
         }
         assign(other, { Reason::Long, w.clause });
      }
      watches.resize(kept);
   }
   return true;
}

// First unique implication point.  The learnt clause has exactly one literal
// of the current level, in _learnt[0].
std::size_t ConeSolver::analyze(Reason conflict)
{
   _learnt.assign(1, 0);
   std::size_t open = 0;                     // literals of this level still to resolve
   const auto visit = [&](Lit q) {
      const Var v = q >> 1;
      if (_seen[v] || _level[v] == 0) return;
      _seen[v] = 1;
      bump(v);
      if (_level[v] == level()) ++open;
      else _learnt.push_back(q);
   };

   if (conflict.kind == Reason::Binary)
      for (Lit q : _binaryConflict) visit(q);
   Reason why = conflict;
   Lit p = kNoLit;
   std::size_t i = _trail.size();
   for (;;) {
      if (why.kind == Reason::Long) {
         std::uint32_t* const c = &_arena[why.data];
         if (c[0] & 1) ++c[1];                            // a useful learnt clause
         for (std::size_t k = 0, n = c[0] >> 1; k < n; ++k)
            if (c[kHeader + k] != p) visit(c[kHeader + k]);
      }
      else if (p != kNoLit) visit(why.data);
      do --i; while (!_seen[_trail[i] >> 1]);
      p = _trail[i];
      why = _reason[p >> 1];
      _seen[p >> 1] = 0;
      if (--open == 0) break;
   }
   _learnt[0] = p ^ 1;

   _toClear.assign(_learnt.begin() + 1, _learnt.end());
   _learnt.erase(std::remove_if(_learnt.begin() + 1, _learnt.end(),
                                [this](Lit l) { return isRedundant(l); }), _learnt.end());
   for (Lit l : _toClear) _seen[l >> 1] = 0;

   if (_learnt.size() == 1) return 0;
   const auto highest = std::max_element(_learnt.begin() + 1, _learnt.end(),
      [this](Lit a, Lit b) { return _level[a >> 1] < _level[b >> 1]; });
   std::iter_swap(_learnt.begin() + 1, highest);
   return _level[_learnt[1] >> 1];
}

// True if the other learnt literals already imply l.
bool ConeSolver::isRedundant(Lit l) const
{
   const Reason why = _reason[l >> 1];
   const auto covered = [this](Lit q) { return _seen[q >> 1] || _level[q >> 1] == 0; };
   if (why.kind == Reason::None) return false;
   if (why.kind == Reason::Binary) return covered(why.data);
   const std::uint32_t* const c = &_arena[why.data];
   for (std::size_t k = 0, n = c[0] >> 1; k < n; ++k)
      if ((c[kHeader + k] >> 1) != (l >> 1) && !covered(c[kHeader + k])) return false;
   return true;
}

void ConeSolver::addLearnt()
{
   const Lit asserted = _learnt[0];
   if (_learnt.size() == 1) { assign(asserted, { Reason::None, 0 }); return; }
   if (_learnt.size() == 2) {
      _binary[_learnt[0] ^ 1].push_back(_learnt[1]);
      _binary[_learnt[1] ^ 1].push_back(_learnt[0]);
      assign(asserted, { Reason::Binary, _learnt[1] });
      return;
   }
   const ClauseRef c = addClause(_learnt.data(), _learnt.size(), true);
   assign(asserted, { Reason::Long, c });
}

// Removes the less useful half of the learnt clauses.  Only at level 0,
// where no clause is the reason of anything that analyze() will look at.
void ConeSolver::dropWeakClauses()
{
   assert(level() == 0);
   const std::size_t keep = _learnts.size() / 2;
   std::nth_element(_learnts.begin(), _learnts.begin() + keep, _learnts.end(),
      [this](ClauseRef a, ClauseRef b) {
         if (_arena[a + 1] != _arena[b + 1]) return _arena[a + 1] > _arena[b + 1];
         return _arena[a] < _arena[b]; });
   for (std::size_t i = keep; i < _learnts.size(); ++i) _arena[_learnts[i] + 1] = kDeleted;
   _learnts.resize(keep);
   for (ClauseRef c : _learnts) _arena[c + 1] /= 2;
   for (std::vector<Watch>& watches : _watches)
      watches.erase(std::remove_if(watches.begin(), watches.end(),
         [this](const Watch& w) { return _arena[w.clause + 1] == kDeleted; }), watches.end());
}

//--------------------------------------------------------------------------
//   Activity heap
//--------------------------------------------------------------------------
void ConeSolver::bump(Var v)
{
   _activity[v] += _bumpBy;
   if (_heapPos[v] >= 0) heapUp(std::size_t(_heapPos[v]));
}

void ConeSolver::heapInsert(Var v)
{
   _heap.push_back(v);
   heapUp(_heap.size() - 1);
}

ConeSolver::Var ConeSolver::heapPop()
{
   const Var top = _heap[0], last = _heap.back();
   _heapPos[top] = -1;
   _heap.pop_back();
   if (!_heap.empty()) { _heap[0] = last; heapDown(0); }
   return top;
}

void ConeSolver::heapUp(std::size_t i)
{
   const Var v = _heap[i];
   while (i > 0) {
      const std::size_t parent = (i - 1) / 2;
      if (_activity[_heap[parent]] >= _activity[v]) break;
      _heap[i] = _heap[parent];
      _heapPos[_heap[i]] = std::int32_t(i);
      i = parent;
   }
   _heap[i] = v;
   _heapPos[v] = std::int32_t(i);
}

void ConeSolver::heapDown(std::size_t i)
{
   const Var v = _heap[i];
   for (std::size_t child; (child = 2 * i + 1) < _heap.size(); i = child) {
      if (child + 1 < _heap.size() && _activity[_heap[child + 1]] > _activity[_heap[child]]) ++child;
      if (_activity[_heap[child]] <= _activity[v]) break;
      _heap[i] = _heap[child];
      _heapPos[_heap[i]] = std::int32_t(i);
   }
   _heap[i] = v;
   _heapPos[v] = std::int32_t(i);
}

} // namespace core
