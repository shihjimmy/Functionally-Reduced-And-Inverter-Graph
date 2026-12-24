/****************************************************************************
  FileName     [ coneSolver.h ]
  PackageName  [ core ]
  Synopsis     [ ConeSolver: incremental SAT solver for small cones ]
****************************************************************************/

// A CDCL SAT solver (clause learning, two watched literals, VSIDS, restarts)
// made for SAT sweeping, where one circuit gets thousands of small questions:
// "can these two nodes differ?".
//
// The difference from a general solver such as MiniSat is the SCOPE.  A
// general solver answers "satisfiable" only when every variable it knows has
// a value.  Here a question is about two cones, so only the variables put in
// scope are decided.  That is sound because everything outside the scope is
// defined by gates: once the scope has values without a conflict, the rest of
// the circuit can always be computed from its inputs.
//
// A literal is 2 * variable + (1 if negated), as in FlatAig.

#ifndef CORE_CONE_SOLVER_H
#define CORE_CONE_SOLVER_H

#include <array>
#include <cstdint>
#include <vector>

#include "flatAig.h"

namespace core {

class ConeSolver
{
public:
   using Var = std::uint32_t;
   enum class Result { Unsat, Sat, Unknown };

   ConeSolver() { reset(); }
   void reset();                       // forget everything, keep the memory

   std::size_t numVars() const { return _level.size(); }
   Var  newVar();
   void addUnit(Lit a);
   void addBinary(Lit a, Lit b);
   void addTernary(Lit a, Lit b, Lit c);
   void addAnd(Lit out, Lit a, Lit b) {          // out == a AND b
      addBinary(out ^ 1, a);
      addBinary(out ^ 1, b);
      addTernary(out, a ^ 1, b ^ 1);
   }
   // The value tried first for v (later: the last value it had).
   void setPhase(Var v, bool value) { _phase[v] = value; }

   void openScope();                   // empty scope
   void addToScope(Var v);

   // Is there an assignment with a (and b) true?  Gives up with Unknown
   // after "conflictLimit" conflicts.
   Result solve(Lit a, std::uint64_t conflictLimit);
   Result solve(Lit a, Lit b, std::uint64_t conflictLimit);
   // After Sat, until the next call that changes the solver.
   bool modelValue(Var v) const { return _value[2 * v] > 0; }

   std::uint64_t numConflicts() const { return _numConflicts; }

private:
   using ClauseRef = std::uint32_t;    // position in _arena
   // Why a variable has its value: nothing (a decision), a binary clause
   // (then the other literal is stored), or a longer clause.
   struct Reason {
      enum Kind : std::uint32_t { None, Binary, Long };
      std::uint32_t kind : 2, data : 30;
   };
   struct Watch { ClauseRef clause; Lit blocker; };
   // Clause layout in _arena: size * 2 + learnt, activity, literals...
   static constexpr std::size_t kHeader = 2;

   Result   search(const Lit* assumptions, std::size_t numAssumptions, std::uint64_t conflictLimit);
   std::size_t level() const { return _levelStart.size(); }
   void     assign(Lit l, Reason why);
   void     backtrack(std::size_t toLevel);
   bool     propagate(Reason& conflict);              // false: conflict
   std::size_t analyze(Reason conflict);              // fills _learnt, returns the level to go back to
   bool     isRedundant(Lit l) const;
   void     addLearnt();
   ClauseRef addClause(const Lit* lits, std::size_t n, bool learnt);
   void     dropWeakClauses();
   void     bump(Var v);

   // Binary max-heap of scope variables, by activity.
   void heapInsert(Var v);
   Var  heapPop();
   void heapUp(std::size_t i);
   void heapDown(std::size_t i);

   std::vector<std::int8_t>    _value;       // per literal: 1 true, -1 false, 0 free
   std::vector<std::uint32_t>  _level;       // per variable, as are the next ones
   std::vector<Reason>         _reason;
   std::vector<double>         _activity;
   std::vector<std::int8_t>    _phase, _seen, _inScope;
   std::vector<std::int32_t>   _heapPos;     // -1: not in the heap

   std::vector<std::vector<Lit>>   _binary;  // l true implies all of _binary[l]
   std::vector<std::vector<Watch>> _watches; // clauses to look at when l becomes true
   std::vector<std::uint32_t>  _arena;
   std::vector<ClauseRef>      _learnts;

   std::vector<Lit>            _trail;       // assigned literals, in order
   std::vector<std::size_t>    _levelStart;
   std::size_t                 _propagated = 0;
   std::vector<Var>            _heap, _scope;
   std::vector<Lit>            _learnt, _toClear;
   std::array<Lit, 2>          _binaryConflict = {};
   double                      _bumpBy = 1;
   bool                        _contradiction = false;   // unsatisfiable without assumptions
   std::uint64_t               _numConflicts = 0;
};

} // namespace core

#endif // CORE_CONE_SOLVER_H
