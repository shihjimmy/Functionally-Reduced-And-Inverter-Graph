/****************************************************************************
  FileName     [ cirVerify.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Independent combinational equivalence checker ]
****************************************************************************/

// See cirVerify.h for what this checks and why it does not use CirGate.
//
// Complexity: parsing and building are O(size of both files); simulation is
// O(nodes) per 64 patterns; each SAT call is NP-hard in the worst case, but
// structural hashing and simulation decide most outputs before SAT is called.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <numeric>
#include <random>
#include <sstream>
#include <unordered_map>
#include "candidateClasses.h"
#include "cirVerify.h"
#include "patternSim.h"
#include "sat.h"

using std::string;
using std::vector;

namespace {

// ---------------------------------------------------------------------------
// 1. A parsed AIGER file (ASCII "aag", combinational only)
// ---------------------------------------------------------------------------
struct AagFile
{
   unsigned         maxVar = 0;
   vector<unsigned> inputs;   // variable ids, in file order
   vector<unsigned> outputs;  // literals, in file order
   vector<unsigned> andLhs;   // AND i defines variable andLhs[i] ...
   vector<unsigned> andIn0;   // ... = literal andIn0[i] & literal andIn1[i]
   vector<unsigned> andIn1;
};

bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// Takes the next number from the front of "in".
bool readUnsigned(std::string_view& in, unsigned& v)
{
   size_t i = 0;
   while (i < in.size() && isSpace(in[i])) ++i;
   const size_t start = i;
   unsigned long long x = 0;
   for (; i < in.size() && in[i] >= '0' && in[i] <= '9' && x <= 0x7fffffff; ++i) x = x * 10 + unsigned(in[i] - '0');
   if (i == start || x > 0x7fffffff) return false;
   in.remove_prefix(i);
   v = unsigned(x);
   return true;
}

// Returns "" on success, otherwise an error message.
string parseAag(const string& text, AagFile& f)
{
   std::string_view in(text);
   unsigned numIn, numLatch, numOut, numAnd;
   if (in.substr(0, 3) != "aag") return "bad header";
   in.remove_prefix(3);
   if (!readUnsigned(in, f.maxVar) ||
       !readUnsigned(in, numIn) || !readUnsigned(in, numLatch) ||
       !readUnsigned(in, numOut) || !readUnsigned(in, numAnd))
      return "bad header";
   if (numLatch != 0) return "latches are not supported";

   const unsigned maxLit = 2 * f.maxVar + 1;
   f.inputs.resize(numIn);
   for (unsigned& v : f.inputs) {
      unsigned lit;
      if (!readUnsigned(in, lit) || lit > maxLit || lit < 2 || lit % 2)
         return "bad input literal";
      v = lit / 2;
   }
   f.outputs.resize(numOut);
   for (unsigned& lit : f.outputs)
      if (!readUnsigned(in, lit) || lit > maxLit) return "bad output literal";
   f.andLhs.resize(numAnd); f.andIn0.resize(numAnd); f.andIn1.resize(numAnd);
   for (unsigned i = 0; i < numAnd; ++i) {
      unsigned lhs;
      if (!readUnsigned(in, lhs) || !readUnsigned(in, f.andIn0[i]) ||
          !readUnsigned(in, f.andIn1[i]) || lhs > maxLit || lhs < 2 || lhs % 2 ||
          f.andIn0[i] > maxLit || f.andIn1[i] > maxLit)
         return "bad AND gate";
      f.andLhs[i] = lhs / 2;
   }
   return "";   // symbol table and comments are ignored
}

// ---------------------------------------------------------------------------
// 2. One structurally hashed graph holding both circuits
//
// Node 0 is constant 0.  A literal is 2 * node + (1 if inverted).  Nodes are
// created fanins-first, so increasing node order is a topological order.
// ---------------------------------------------------------------------------
class Graph
{
public:
   std::size_t size() const             { return _aig.size(); }
   bool isAnd(unsigned n) const         { return _aig.isAnd(n); }
   unsigned in0(unsigned n) const       { return _aig.in0(n); }
   unsigned in1(unsigned n) const       { return _aig.in1(n); }
   const core::FlatAig& aig() const     { return _aig; }

   unsigned newInput() {
      const unsigned n = _aig.addInput();
      _pis.push_back(n);
      return 2 * n;
   }
   // Undefined signal with AIGER variable id "var": one free node per id,
   // shared by both circuits.
   unsigned freeVar(unsigned var) {
      const auto [it, isNew] = _freeOf.try_emplace(var, 0);
      if (isNew) {
         it->second = 2 * _aig.addInput();
         _free.push_back({ it->second / 2, var });
      }
      return it->second;
   }
   struct Free { unsigned node, var; };
   const vector<unsigned>& pis() const   { return _pis; }
   const vector<Free>&     frees() const { return _free; }

   // a & b, with trivial simplification and structural hashing: O(1) average
   unsigned mkAnd(unsigned a, unsigned b) {
      if (a > b) std::swap(a, b);
      if (a == 0 || a == (b ^ 1)) return 0;   // 0 & x, x & ~x
      if (a == 1 || a == b) return b;         // 1 & x, x & x
      const auto [it, isNew] = _strash.try_emplace((uint64_t(a) << 32) | b, 0);
      if (isNew) it->second = 2 * _aig.addAnd(a, b);
      return it->second;
   }

private:
   core::FlatAig _aig;
   std::unordered_map<uint64_t, unsigned> _strash;
   std::unordered_map<unsigned, unsigned> _freeOf;   // AIGER variable -> literal
   vector<unsigned> _pis;                            // nodes, in order
   vector<Free>     _free;                           // in order of creation
};

// Builds one parsed file into the graph.  "inputs" are the graph literals of
// the shared PIs.  Fills "outputs" with the graph literal of every output.
// Iterative DFS (no recursion: real circuits can be very deep).
string buildInto(const AagFile& f, const vector<unsigned>& inputs, Graph& g,
                 vector<unsigned>& outputs)
{
   const unsigned UNSET = ~0u;
   vector<unsigned> lit(f.maxVar + 1, UNSET);     // AIGER var -> graph literal
   vector<unsigned> andOf(f.maxVar + 1, UNSET);   // AIGER var -> AND index
   vector<char>     onStack(f.maxVar + 1, 0);

   lit[0] = 0;
   for (size_t i = 0; i < f.inputs.size(); ++i) {
      if (lit[f.inputs[i]] != UNSET) return "input defined twice";
      lit[f.inputs[i]] = inputs[i];
   }
   for (unsigned i = 0; i < f.andLhs.size(); ++i) {
      const unsigned v = f.andLhs[i];
      if (lit[v] != UNSET || andOf[v] != UNSET) return "variable defined twice";
      andOf[v] = i;
   }

   vector<unsigned> stack;
   for (unsigned out : f.outputs) {
      stack.push_back(out / 2);
      while (!stack.empty()) {
         const unsigned v = stack.back();
         if (lit[v] != UNSET) { stack.pop_back(); continue; }
         if (andOf[v] == UNSET) {                 // used but never defined
            lit[v] = g.freeVar(v); stack.pop_back(); continue;
         }
         const unsigned a = f.andIn0[andOf[v]], b = f.andIn1[andOf[v]];
         const bool readyA = lit[a / 2] != UNSET, readyB = lit[b / 2] != UNSET;
         if (readyA && readyB) {
            lit[v] = g.mkAnd(lit[a / 2] ^ (a & 1), lit[b / 2] ^ (b & 1));
            onStack[v] = 0;
            stack.pop_back();
            continue;
         }
         if (onStack[v]) return "combinational loop";   // revisited before done
         onStack[v] = 1;
         if (!readyA) { if (onStack[a / 2]) return "combinational loop"; stack.push_back(a / 2); }
         if (!readyB) { if (onStack[b / 2]) return "combinational loop"; stack.push_back(b / 2); }
      }
      outputs.push_back(lit[out / 2] ^ (out & 1));
   }
   return "";
}

// ---------------------------------------------------------------------------
// 3. Counter-examples
// ---------------------------------------------------------------------------
// "bitOf(node)" is the value of an input or free node.
template <class BitOf>
VerifyMismatch makeMismatch(size_t output, const Graph& g, BitOf bitOf)
{
   VerifyMismatch m;
   m.output = output;
   for (unsigned n : g.pis()) m.piValues += bitOf(n) ? '1' : '0';
   for (const Graph::Free& f : g.frees()) {
      if (!m.undefs.empty()) m.undefs += ' ';
      m.undefs += "v" + std::to_string(f.var) + "=" + (bitOf(f.node) ? "1" : "0");
   }
   return m;
}

// Evaluates the graph for the reported values: true iff literals a and b
// really differ.
bool confirms(const Graph& g, const VerifyMismatch& m, unsigned a, unsigned b)
{
   vector<char> value(g.size(), 0);
   for (size_t i = 0; i < g.pis().size(); ++i) value[g.pis()[i]] = m.piValues[i] == '1';
   std::istringstream undefs(m.undefs);
   string assignment;
   for (const Graph::Free& f : g.frees())
      if (undefs >> assignment) value[f.node] = assignment.back() == '1';
   const auto valueOf = [&](unsigned lit) { return (value[lit / 2] != 0) != ((lit & 1) != 0); };
   for (unsigned n = 0; n < g.size(); ++n)
      if (g.isAnd(n)) value[n] = valueOf(g.in0(n)) && valueOf(g.in1(n));
   return valueOf(a) != valueOf(b);
}

// ---------------------------------------------------------------------------
// 4. SAT sweeping
//
// Proving a big output pair with one SAT call can take minutes.  Instead we
// walk the graph in topological order and prove inner nodes equal first.  A
// proven node is replaced by its representative in everything that follows,
// so every later question is only about the region between proven points.
//
// Simulation suggests which nodes to compare (core::CandidateClasses).  It is
// only a hint: a wrong hint costs a SAT call, it cannot make two different
// nodes "equal".  Equality always comes from structure or from MiniSat.
// ---------------------------------------------------------------------------
class ProvenNodes
{
public:
   explicit ProvenNodes(const Graph& g)
      : _g(g), _rep(g.size()), _in0(g.size(), 0), _in1(g.size(), 0),
        _var(g.size(), kNoVar), _seen(g.size(), 0),
        _sim(g.aig(), 1), _classes(g.size(), allNodes(g)) {
      for (unsigned n = 0; n < g.size(); ++n) _rep[n] = 2 * n;
      _byFanins.reserve(g.size());
   }

   // Sweeps every node; progress(done, total) is called now and then.
   template <class Progress>
   void sweep(Progress progress) {
      core::PatternSim block(_g.aig(), kBlockWords);
      for (int i = 0; i < kRandomBlocks; ++i) {
         for (unsigned n : _g.aig().inputs())
            for (size_t k = 0; k < kBlockWords; ++k) block.words(n)[k] = _rng();
         block.run();
         _classes.refineAll(block);
      }
      for (unsigned n = 0; n < _g.size(); ++n) {
         if ((n & 1023) == 0) progress(n, _g.size());
         if (!_g.isAnd(n) || mergeByStructure(n)) continue;
         for (unsigned r; (r = candidateFor(n)) != n; ) {
            const unsigned lit = 2 * r + (_classes.phase(n) != _classes.phase(r));
            if (prove(2 * n, lit)) { _rep[n] = lit; break; }
            splitByModel(n);
            if (candidateFor(n) == r) break;        // cannot happen; never loop on it
         }
      }
      progress(_g.size(), _g.size());
   }

   // True iff literals a and b are proven equal; otherwise modelBit() gives
   // input values for which they differ.
   bool proveEqual(unsigned a, unsigned b) {
      a = repLit(a);
      b = repLit(b);
      return a == b || prove(a, b);
   }
   // An input that the last question did not depend on reads as 0.
   bool modelBit(unsigned node) const {
      return _var[node] != kNoVar && _solver->getValue(_var[node]) == 1; }

private:
   static constexpr size_t kBlockWords    = 8;
   static constexpr int    kRandomBlocks  = 8;       // 8 x 8 words = 4096 patterns
   static constexpr size_t kMaxSolverVars = 300;    // MiniSat assigns every variable it has
   static constexpr Var    kNoVar         = -1;

   static vector<unsigned> allNodes(const Graph& g) {
      vector<unsigned> v(g.size());
      std::iota(v.begin(), v.end(), 0u);
      return v;
   }

   unsigned repLit(unsigned lit) const { return _rep[lit / 2] ^ (lit & 1); }

   // Replaces the fanins of n by their representatives.  If that makes n
   // trivial, or the same as an AND that exists already, n is merged.
   bool mergeByStructure(unsigned n) {
      unsigned a = repLit(_g.in0(n)), b = repLit(_g.in1(n));
      if (a > b) std::swap(a, b);
      _in0[n] = a;
      _in1[n] = b;
      if (a == 0 || a == (b ^ 1)) { _rep[n] = 0; return true; }
      if (a == 1 || a == b)       { _rep[n] = b; return true; }
      const auto [it, isNew] = _byFanins.try_emplace((uint64_t(a) << 32) | b, n);
      if (isNew) return false;
      _rep[n] = _rep[it->second];
      return true;
   }

   // The first node of n's class that stands for itself, or n.
   unsigned candidateFor(unsigned n) const {
      const auto c = _classes.classOf(n);
      if (c == core::CandidateClasses::kNone) return n;
      for (unsigned m : _classes.members(c)) {
         if (m >= n) break;
         if (_rep[m] == 2 * m) return m;
      }
      return n;
   }

   // Fills _cone (AND nodes, fanins first) and _support (inputs) with
   // everything a and b depend on, using the representatives as fanins.
   void collectCones(unsigned a, unsigned b) {
      ++_stamp;
      _cone.clear();
      _support.clear();
      for (unsigned root : { a, b }) {
         _stack.push_back(root);
         while (!_stack.empty()) {
            const unsigned n = _stack.back();
            if (_seen[n] == _stamp) { _stack.pop_back(); continue; }
            if (_g.isAnd(n)) {
               const unsigned x = _in0[n] / 2, y = _in1[n] / 2;
               const bool ready = _seen[x] == _stamp && _seen[y] == _stamp;
               if (_seen[x] != _stamp) _stack.push_back(x);
               if (_seen[y] != _stamp) _stack.push_back(y);
               if (!ready) continue;
               _cone.push_back(n);
            }
            else _support.push_back(n);
            _seen[n] = _stamp;
            _stack.pop_back();
         }
      }
   }

   // Asks MiniSat whether a != b is possible.
   bool prove(unsigned a, unsigned b) {
      if (!_solver || _numVars > kMaxSolverVars) startSolver();
      collectCones(a / 2, b / 2);
      for (unsigned n : _support)
         if (_var[n] == kNoVar) giveVar(n);
      for (unsigned n : _cone)
         if (_var[n] == kNoVar) {
            giveVar(n);
            _solver->addAigCNF(_var[n], _var[_in0[n] / 2], _in0[n] & 1, _var[_in1[n] / 2], _in1[n] & 1);
         }
      const Var differ = _solver->newVar();
      ++_numVars;
      _solver->addXorCNF(differ, _var[a / 2], a & 1, _var[b / 2], b & 1);
      _solver->assumeRelease();
      _solver->assumeProperty(differ, true);
      if (_solver->assumpSolve()) return false;
      _solver->assertProperty(differ, false);         // proven: later proofs may use it
      return true;
   }
   void giveVar(unsigned n) {
      _var[n] = _solver->newVar();
      _haveVar.push_back(n);
      ++_numVars;
   }
   void startSolver() {
      for (unsigned n : _haveVar) _var[n] = kNoVar;
      _haveVar.clear();
      _numVars = 0;
      _solver = std::make_unique<SatSolver>();
      _solver->initialize();
      giveVar(0);
      _solver->assertProperty(_var[0], false);        // node 0 is constant 0
   }

   // The model tells n and its candidate apart.  Simulates it, together with
   // 63 patterns that differ from it in one input; other inputs are random.
   void splitByModel(unsigned current) {
      for (unsigned n : _g.aig().inputs()) *_sim.words(n) = _rng();
      for (unsigned n : _support) *_sim.words(n) = modelBit(n) ? ~0ULL : 0;
      for (int bit = 1; bit < 64; ++bit) *_sim.words(_support[_rng() % _support.size()]) ^= 1ULL << bit;
      if (_numSplits++ % 32 == 0) dropFinished(current);
      _sim.run(_simOrder);
      _classes.refineAll(_sim);
   }
   void dropFinished(unsigned current) {
      _classes.prune(current, [this](unsigned n) { return _rep[n] != 2 * n; });
      _simOrder = core::nodesToSimulate(_g.aig(), _classes);
   }

   const Graph&          _g;
   vector<unsigned>      _rep;             // node -> literal it is proven equal to
   vector<unsigned>      _in0, _in1;       // fanins, after replacement
   std::unordered_map<uint64_t, unsigned> _byFanins;

   std::unique_ptr<SatSolver> _solver;     // replaced by an empty one when it gets big
   size_t                _numVars = 0;
   vector<Var>           _var;             // node -> variable in _solver, or kNoVar
   vector<unsigned>      _haveVar;

   vector<unsigned>      _cone, _support, _stack, _seen;
   unsigned              _stamp = 0;

   std::mt19937_64       _rng{1};
   core::PatternSim      _sim;
   core::CandidateClasses _classes;
   vector<unsigned>      _simOrder;
   size_t                _numSplits = 0;
};

} // namespace

// ---------------------------------------------------------------------------
// 5. The checker
// ---------------------------------------------------------------------------
VerifyResult verifyAag(const string& aagA, const string& aagB,
                       const VerifyProgress& progress)
{
   VerifyResult r;
   AagFile fa, fb;
   string err = parseAag(aagA, fa);
   if (err.empty()) { err = parseAag(aagB, fb); if (!err.empty()) err = "second circuit: " + err; }
   else err = "first circuit: " + err;
   if (!err.empty()) { r.error = err; return r; }
   if (fa.inputs.size() != fb.inputs.size()) { r.error = "different number of inputs"; return r; }
   if (fa.outputs.size() != fb.outputs.size()) { r.error = "different number of outputs"; return r; }

   Graph g;
   vector<unsigned> inputs;                          // literals
   for (size_t i = 0; i < fa.inputs.size(); ++i) inputs.push_back(g.newInput());
   vector<unsigned> outA, outB;
   if (!(err = buildInto(fa, inputs, g, outA)).empty()) { r.error = "first circuit: " + err; return r; }
   if (!(err = buildInto(fb, inputs, g, outB)).empty()) { r.error = "second circuit: " + err; return r; }

   const size_t n = outA.size();
   r.ok = true;
   r.numOutputs = n;
   enum State { OPEN, SAME, DIFF };
   vector<State> state(n, OPEN);
   size_t done = 0;
   auto report = [&]() { ++done; if (progress) progress("Checking outputs", done, n); };

   // (1) structural hashing
   for (size_t i = 0; i < n; ++i)
      if (outA[i] == outB[i]) { state[i] = SAME; ++r.byStructure; report(); }

   // (2) random simulation: 16 x 64 patterns
   core::PatternSim sim(g.aig(), 1);
   std::mt19937_64 rng(2);
   const auto wordOf = [&](unsigned lit) { return *sim.words(lit / 2) ^ core::maskOf(lit & 1); };
   for (int round = 0; round < 16 && done < n; ++round) {
      for (unsigned i : g.aig().inputs()) *sim.words(i) = rng();
      sim.run();
      for (size_t i = 0; i < n; ++i) {
         if (state[i] != OPEN) continue;
         const uint64_t diff = wordOf(outA[i]) ^ wordOf(outB[i]);
         if (!diff) continue;
         unsigned b = 0;
         while (!((diff >> b) & 1)) ++b;
         if (r.mismatches.size() < VerifyResult::MAX_LISTED)
            r.mismatches.push_back(makeMismatch(i, g, [&](unsigned node) { return (*sim.words(node) >> b) & 1; }));
         ++r.numDiffering;
         state[i] = DIFF;
         report();
      }
   }

   // (3) SAT sweeping, then SAT on the outputs that are still open
   if (done < n) {
      ProvenNodes proven(g);
      proven.sweep([&](size_t k, size_t total) { if (progress) progress("Sweeping nodes", k, total); });
      for (size_t i = 0; i < n; ++i) {
         if (state[i] != OPEN) continue;
         if (proven.proveEqual(outA[i], outB[i])) { state[i] = SAME; ++r.bySat; }
         else {
            if (r.mismatches.size() < VerifyResult::MAX_LISTED)
               r.mismatches.push_back(makeMismatch(i, g, [&](unsigned node) { return proven.modelBit(node); }));
            ++r.numDiffering;
            state[i] = DIFF;
         }
         report();
      }
   }

   // Never report a counter-example that does not reproduce.
   for (const VerifyMismatch& m : r.mismatches)
      if (!confirms(g, m, outA[m.output], outB[m.output])) {
         r.ok = false;
         r.error = "internal error: counter-example for output " +
                   std::to_string(m.output) + " does not reproduce";
         return r;
      }

   // Mismatches were found in two phases; list them by output index.
   std::sort(r.mismatches.begin(), r.mismatches.end(),
             [](const VerifyMismatch& x, const VerifyMismatch& y) { return x.output < y.output; });
   return r;
}
