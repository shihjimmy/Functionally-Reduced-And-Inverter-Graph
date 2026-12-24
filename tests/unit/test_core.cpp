// The algorithm core against brute force: on small problems every answer can
// be checked by trying all inputs.
#include <algorithm>
#include <random>
#include <vector>
#include <gtest/gtest.h>
#include "candidateClasses.h"
#include "coneSolver.h"
#include "patternSim.h"
#include "sat.h"
#include "satSweeper.h"

// Inside core, because MiniSat (sat.h) has a global Lit of its own.
namespace core {

using Result = ConeSolver::Result;

// --- ConeSolver ----------------------------------------------------------------

namespace {

struct Formula
{
   unsigned numVars;
   std::vector<std::vector<Lit>> clauses;          // 1 to 3 literals each

   bool satisfiedBy(unsigned assignment) const {
      const auto isTrue = [&](Lit l) { return ((assignment >> (l / 2)) & 1) != (l & 1); };
      for (const auto& c : clauses) {
         bool any = false;
         for (Lit l : c) any |= isTrue(l);
         if (!any) return false;
      }
      return true;
   }
   bool satisfiable(Lit assumption) const {
      for (unsigned a = 0; a < (1u << numVars); ++a)
         if (((a >> (assumption / 2)) & 1) != (assumption & 1) && satisfiedBy(a)) return true;
      return false;
   }
};

Formula randomFormula(std::mt19937& rng, unsigned numVars, unsigned numClauses, bool only3 = false)
{
   Formula f{ numVars, {} };
   for (unsigned i = 0; i < numClauses; ++i) {
      std::vector<unsigned> vars(numVars);
      for (unsigned v = 0; v < numVars; ++v) vars[v] = v;
      std::shuffle(vars.begin(), vars.end(), rng);
      std::vector<Lit> c;
      const unsigned size = only3 ? 3 : rng() % 20 == 0 ? 1 : rng() % 4 == 0 ? 2 : 3;
      for (unsigned k = 0; k < size; ++k) c.push_back(makeLit(vars[k], rng() & 1));
      f.clauses.push_back(c);
   }
   return f;
}

void load(ConeSolver& s, const Formula& f)
{
   while (s.numVars() < f.numVars) s.newVar();
   for (const auto& c : f.clauses) {
      if (c.size() == 1) s.addUnit(c[0]);
      else if (c.size() == 2) s.addBinary(c[0], c[1]);
      else s.addTernary(c[0], c[1], c[2]);
   }
   s.openScope();
   for (unsigned v = 0; v < f.numVars; ++v) s.addToScope(v);
}

} // namespace

TEST(ConeSolver, AgreesWithBruteForce)
{
   std::mt19937 rng(1);
   unsigned numSat = 0, numUnsat = 0;
   for (int round = 0; round < 3000; ++round) {
      const unsigned vars = 3 + rng() % 10;
      const Formula f = randomFormula(rng, vars, unsigned(vars * (3 + rng() % 3)));
      ConeSolver s;
      load(s, f);
      for (int q = 0; q < 6; ++q) {                   // several questions to one solver
         const Lit a = makeLit(rng() % vars, rng() & 1);
         const Result r = s.solve(a, ~0ULL);
         ASSERT_EQ(r == Result::Sat, f.satisfiable(a)) << "round " << round;
         if (r != Result::Sat) { ++numUnsat; continue; }
         ++numSat;
         unsigned model = 0;
         for (unsigned v = 0; v < vars; ++v) model |= unsigned(s.modelValue(v)) << v;
         ASSERT_TRUE(f.satisfiedBy(model)) << "round " << round;
      }
   }
   EXPECT_GT(numSat, 1000u);                          // the test must see both answers
   EXPECT_GT(numUnsat, 1000u);
}

// Bigger formulas near the hard ratio, where learning, restarts and clause
// removal matter; MiniSat is the judge.
TEST(ConeSolver, AgreesWithMiniSat)
{
   std::mt19937 rng(2);
   std::uint64_t conflicts = 0;
   for (int round = 0; round < 60; ++round) {
      const unsigned vars = 100 + rng() % 60;
      const Formula f = randomFormula(rng, vars, unsigned(vars * 4.1), true);
      ConeSolver s;
      load(s, f);
      Solver judge;
      for (unsigned v = 0; v < vars; ++v) judge.newVar();
      for (const auto& c : f.clauses) {
         vec<::Lit> lits;
         for (Lit l : c) lits.push(::Lit(int(l / 2), l & 1));
         judge.addClause(lits);
      }
      for (int q = 0; q < 4; ++q) {
         const Lit a = makeLit(rng() % vars, rng() & 1);
         vec<::Lit> assumption;
         assumption.push(::Lit(int(a / 2), a & 1));
         const bool expected = judge.okay() && judge.solve(assumption);
         ASSERT_EQ(s.solve(a, ~0ULL) == Result::Sat, expected) << "round " << round;
      }
      conflicts += s.numConflicts();
   }
   EXPECT_GT(conflicts, 2000u);
}

TEST(ConeSolver, GivesUpAtTheLimit)
{
   std::mt19937 rng(3);
   const Formula f = randomFormula(rng, 250, 1075, true);    // hard
   ConeSolver s;
   load(s, f);
   EXPECT_EQ(s.solve(makeLit(0), 10), Result::Unknown);
}

// --- SatSweeper ------------------------------------------------------------------

namespace {

FlatAig randomAig(std::mt19937& rng, unsigned inputs, unsigned ands)
{
   FlatAig g;
   for (unsigned i = 0; i < inputs; ++i) g.addInput();
   for (unsigned i = 0; i < ands; ++i) {
      const auto pick = [&] {
         const unsigned recent = std::min<unsigned>(unsigned(g.size()), 12);
         const unsigned n = rng() % 3 ? unsigned(g.size()) - 1 - rng() % recent : rng() % unsigned(g.size());
         return makeLit(n, rng() & 1);
      };
      const Lit a = pick(), b = pick();
      g.addAnd(a, b);
   }
   return g;
}

// All 2^inputs values of every node.
std::vector<std::vector<bool>> truthTables(const FlatAig& g)
{
   const unsigned rows = 1u << g.inputs().size();
   std::vector<std::vector<bool>> t(g.size(), std::vector<bool>(rows));
   for (unsigned i = 0; i < g.inputs().size(); ++i)
      for (unsigned r = 0; r < rows; ++r) t[g.inputs()[i]][r] = (r >> i) & 1;
   for (Node n = 0; n < g.size(); ++n)
      if (g.isAnd(n))
         for (unsigned r = 0; r < rows; ++r)
            t[n][r] = (t[nodeOf(g.in0(n))][r] != isInverted(g.in0(n))) &&
                      (t[nodeOf(g.in1(n))][r] != isInverted(g.in1(n)));
   return t;
}

// The sweeper must find exactly the equal nodes: every replacement is right,
// and two nodes that stand for themselves are different.
void expectExact(const FlatAig& g, const std::vector<Lit>& rep, const std::vector<std::vector<bool>>& t)
{
   std::vector<Node> self;
   for (Node n = 0; n < g.size(); ++n) {
      const Node r = nodeOf(rep[n]);
      ASSERT_LE(r, n);
      std::vector<bool> expected = t[r];
      if (isInverted(rep[n])) expected.flip();
      ASSERT_EQ(t[n], expected) << "node " << n << " is not equal to its replacement";
      if (r == n) self.push_back(n);
   }
   for (Node a : self)
      for (Node b : self) {
         if (a >= b) continue;
         std::vector<bool> inverted = t[b];
         inverted.flip();
         ASSERT_TRUE(t[a] != t[b] && t[a] != inverted) << "nodes " << a << " and " << b << " are equal";
      }
}

} // namespace

TEST(SatSweeper, FindsExactlyTheEqualNodes)
{
   std::mt19937 rng(4);
   for (int round = 0; round < 300; ++round) {
      const FlatAig g = randomAig(rng, 1 + rng() % 8, 5 + rng() % 120);
      SatSweeper sweeper(g);
      expectExact(g, sweeper.run(), truthTables(g));
      if (HasFatalFailure()) FAIL() << "round " << round;
   }
}

// More than 12 inputs: the sweeper can no longer try all patterns of the
// whole circuit, so exhaustive cones and SAT have to do the work.
TEST(SatSweeper, FindsExactlyTheEqualNodesWithProofs)
{
   std::mt19937 rng(5);
   std::size_t bySat = 0, byExhaustive = 0;
   for (int round = 0; round < 25; ++round) {
      const FlatAig g = randomAig(rng, 14, 260);
      SatSweeper sweeper(g);
      expectExact(g, sweeper.run(), truthTables(g));
      if (HasFatalFailure()) FAIL() << "round " << round;
      bySat += sweeper.stats().bySat;
      byExhaustive += sweeper.stats().byExhaustive;
   }
   EXPECT_GT(bySat + byExhaustive, 50u);
}

TEST(SatSweeper, NeverReplacesByAForbiddenNode)
{
   FlatAig g;
   const Node free = g.addInput(), a = g.addInput(), b = g.addInput();
   const Node x = g.addAnd(makeLit(a), makeLit(b));
   const Node y = g.addAnd(makeLit(a), makeLit(x));           // == x
   const Node t = g.addAnd(makeLit(free), makeLit(a));
   const Node u = g.addAnd(makeLit(free), makeLit(a, true));
   const Node v = g.addAnd(makeLit(t, true), makeLit(u, true));   // == !free
   std::vector<char> forbidden(g.size(), 0);
   forbidden[free] = 1;
   const std::vector<Lit> rep = SatSweeper(g, forbidden).run();
   EXPECT_EQ(rep[y], makeLit(x));
   EXPECT_EQ(rep[v], makeLit(v));
}

// --- CandidateClasses --------------------------------------------------------------

// Equal under the first pattern and opposite under the second: such a pair
// must be separated, although each word alone looks "equal up to inversion".
TEST(CandidateClasses, ThePhaseOfANodeIsFixed)
{
   FlatAig g;
   const Node a = g.addInput(), b = g.addInput(), c = g.addInput();
   PatternSim sim(g, 2);
   sim.words(a)[0] = 5;  sim.words(b)[0] = 5;   sim.words(c)[0] = ~Word(5);
   sim.words(a)[1] = 9;  sim.words(b)[1] = ~Word(9);  sim.words(c)[1] = ~Word(9);
   CandidateClasses classes(g.size(), { a, b, c });
   classes.openBlock(sim);
   classes.refine(sim, 0);
   EXPECT_EQ(classes.numClasses(), 1u);
   EXPECT_EQ(classes.numMembers(), 3u);
   classes.refine(sim, 1);
   EXPECT_EQ(classes.numClasses(), 1u);
   EXPECT_EQ(classes.classOf(a), classes.classOf(c));
   EXPECT_EQ(classes.classOf(b), CandidateClasses::kNone);
}

} // namespace core
