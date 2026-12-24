/****************************************************************************
  FileName     [ cirSim.cpp ]
  PackageName  [ cir ]
  Synopsis     [ The simulation commands ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include <algorithm>
#include <istream>
#include <iostream>
#include <string>
#include <string_view>

#include "patternSim.h"
#include "simState.h"

using core::Node;
using core::Word;
using std::cerr;
using std::cout;
using std::endl;
using std::flush;

namespace {

constexpr std::size_t kBits  = 64;     // patterns in a word
constexpr std::size_t kWords = 8;      // words simulated in one walk

// Splits a stream into white-space separated words, reading big blocks (a
// pattern file can be tens of megabytes).
class TokenReader
{
public:
   explicit TokenReader(std::istream& in) : _in(in) {}

   // Empty at the end.  Valid until the next call.
   std::string_view next() {
      for (;;) {
         while (_pos < _end && isSpace(_buf[_pos])) ++_pos;
         std::size_t stop = _pos;
         while (stop < _end && !isSpace(_buf[stop])) ++stop;
         if (stop < _end || !fill()) {
            const std::string_view token(_buf.data() + _pos, stop - _pos);
            _pos = stop;
            return token;
         }
      }
   }

private:
   static bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

   // Moves the unfinished token to the front and reads more behind it.
   bool fill() {
      if (!_in) return false;
      std::copy(_buf.begin() + std::ptrdiff_t(_pos), _buf.begin() + std::ptrdiff_t(_end), _buf.begin());
      _end -= _pos;
      _pos = 0;
      if (_buf.size() < _end + kBlock) _buf.resize(_end + kBlock);
      _in.read(_buf.data() + _end, std::streamsize(kBlock));
      _end += std::size_t(_in.gcount());
      return true;
   }

   static constexpr std::size_t kBlock = std::size_t(1) << 20;
   std::istream&     _in;
   std::vector<char> _buf;
   std::size_t       _pos = 0, _end = 0;
};

} // namespace

// The arrays needed while one command runs.
class SimState::Run
{
public:
   Run(SimState& state, const Netlist& netlist, std::ostream* log)
      : _state(state), _netlist(netlist), _log(log), _view(netlist), _sim(_view.aig, kWords),
        _classes(_view.aig.size(), state._haveGroups ? core::CandidateClasses::Members() : candidates())
   {
      if (!state._haveGroups) return;
      for (const IdList& group : state._groups) {      // continue from the last command
         core::CandidateClasses::Members m;
         for (unsigned lit : group) {
            if (!netlist.gate(lit / 2)) continue;
            m.push_back(_view.nodeOfId[lit / 2]);
            _classes.setPhase(m.back(), lit & 1);
         }
         _classes.addClass(std::move(m));
      }
   }

   Word& input(std::size_t pi, std::size_t word) { return _sim.words(_view.aig.inputs()[pi])[word]; }

   // UNDEF gates are simulated as 0, as the specification says.  Only the
   // gates that groups still depend on are evaluated; that set shrinks fast
   // at first, so it is computed again after 1, 2, 4, 8... blocks.
   void evaluate() {
      if (_log) _sim.run();
      else {
         if ((_numBlocks & (_numBlocks - 1)) == 0) _order = core::nodesToSimulate(_view.aig, _classes);
         ++_numBlocks;
         _sim.run(_order);
      }
      _classes.openBlock(_sim);
   }
   // Uses the patterns of one word (the last word of a file may have fewer
   // than 64) and shows the number of groups.
   void use(std::size_t word, std::size_t numPatterns) {
      if (_log) writeLog(word, numPatterns);
      _classes.refine(_sim, word);
      _lastWord = word;
      _numPatterns += numPatterns;
      cout << "\rTotal #FEC Group = " << _classes.numClasses() << flush;
   }
   const core::CandidateClasses& classes() const { return _classes; }

   void finish() {
      if (_numPatterns > 0) {
         _sim.run();                              // now the values of all gates
         _state._value.assign(_netlist.numIds(), 0);
         for (Node n = 0; n < _view.aig.size(); ++n)
            _state._value[_view.gateOf[n]->getGid()] = _sim.words(n)[_lastWord];
         for (const CirPoGate* po : _netlist.pos())
            _state._value[po->getGid()] = valueOf(_view.litOf(po->in0()), _lastWord);
         _state.setGroups(_netlist, _view, _classes);
      }
      cout << "\r" << _numPatterns << " patterns simulated." << endl;
   }

private:
   core::CandidateClasses::Members candidates() const {
      core::CandidateClasses::Members all(1, 0);        // constant 0 and every AND
      for (Node n = 1; n < _view.aig.size(); ++n)
         if (_view.aig.isAnd(n)) all.push_back(n);
      return all;
   }
   Word valueOf(core::Lit l, std::size_t word) const {
      return _sim.words(core::nodeOf(l))[word] ^ core::maskOf(core::isInverted(l)); }

   // One line per pattern: "<PI bits> <PO bits>".
   void writeLog(std::size_t word, std::size_t numPatterns) {
      std::string line;
      for (std::size_t k = 0; k < numPatterns; ++k) {
         line.clear();
         for (std::size_t i = 0; i < _netlist.pis().size(); ++i) line += char('0' + ((input(i, word) >> k) & 1));
         line += ' ';
         for (const CirPoGate* po : _netlist.pos())
            line += char('0' + ((valueOf(_view.litOf(po->in0()), word) >> k) & 1));
         *_log << line << '\n';
      }
   }

   SimState&              _state;
   const Netlist&         _netlist;
   std::ostream*          _log;
   FlatView               _view;
   core::PatternSim       _sim;
   core::CandidateClasses _classes;
   std::vector<Node>      _order;
   std::size_t            _numBlocks = 0, _lastWord = 0, _numPatterns = 0;
};

// Stops when a number of words in a row has not split any group.  Bigger
// circuits get more patience, because there one word finds less.
void SimState::simulateRandom(const Netlist& netlist, std::ostream* log)
{
   Run run(*this, netlist, log);
   const std::size_t patience = std::clamp<std::size_t>(netlist.numAigs() / 100, 4, 32);
   std::size_t unchanged = 0, groups = _groups.size(), members = 0;
   for (const IdList& g : _groups) members += g.size();
   while (unchanged < patience) {
      for (std::size_t w = 0; w < kWords; ++w)
         for (std::size_t i = 0; i < netlist.pis().size(); ++i) run.input(i, w) = _rng();
      run.evaluate();
      for (std::size_t w = 0; w < kWords && unchanged < patience; ++w) {
         run.use(w, kBits);
         const bool changed = run.classes().numClasses() != groups || run.classes().numMembers() != members;
         groups  = run.classes().numClasses();
         members = run.classes().numMembers();
         unchanged = changed ? 0 : unchanged + 1;
      }
   }
   run.finish();
}

void SimState::simulateFile(const Netlist& netlist, std::istream& patterns, std::ostream* log)
{
   Run run(*this, netlist, log);
   const std::size_t numPis = netlist.pis().size();
   TokenReader reader(patterns);
   std::vector<Word> bits(numPis, 0);         // the word being filled, one per PI
   std::size_t inWord = 0, fullWords = 0;

   const auto storeWord = [&] {
      for (std::size_t i = 0; i < numPis; ++i) run.input(i, fullWords) = bits[i];
      std::fill(bits.begin(), bits.end(), 0);
      ++fullWords;
   };
   const auto simulateWords = [&](std::size_t patternsInLast) {
      if (fullWords == 0) return;
      run.evaluate();
      for (std::size_t w = 0; w < fullWords; ++w) run.use(w, w + 1 < fullWords ? kBits : patternsInLast);
      fullWords = 0;
   };

   bool bad = false;
   for (std::string_view p; !(p = reader.next()).empty(); ) {
      if (p.size() != numPis) {
         simulateWords(kBits);
         cerr << "\nError: Pattern(" << p << ") length(" << p.size()
              << ") does not match the number of inputs(" << numPis << ") in a circuit!!" << endl;
         bad = true;
         break;
      }
      unsigned char notBinary = 0;
      for (std::size_t i = 0; i < numPis; ++i) {
         const unsigned char c = (unsigned char)(p[i] ^ '0');
         notBinary |= c & 0xFE;
         bits[i] |= Word(c & 1) << inWord;
      }
      if (notBinary) {
         simulateWords(kBits);
         cerr << "\nError: Pattern(" << p << ") contains a non-0/1 character(\'"
              << p[p.find_first_not_of("01")] << "\')." << endl;
         bad = true;
         break;
      }
      if (++inWord == kBits) {
         inWord = 0;
         storeWord();
         if (fullWords == kWords) simulateWords(kBits);
      }
   }
   if (!bad && inWord > 0) {                  // the unused bits are all-0 patterns
      if (fullWords == kWords) simulateWords(kBits);
      storeWord();
      simulateWords(inWord);
   }
   else if (!bad) simulateWords(kBits);
   run.finish();
}

//----------------------------------------------------------------------
//    FEC groups
//----------------------------------------------------------------------
void SimState::setGroups(const Netlist& netlist, const FlatView& view, const core::CandidateClasses& classes)
{
   clearGroups();
   _haveGroups = true;
   _groups.reserve(classes.numClasses());
   for (std::size_t c = 0; c < classes.numSlots(); ++c) {
      if (classes.members(c).empty()) continue;
      IdList group;
      for (Node n : classes.members(c)) group.push_back(view.gateOf[n]->getGid() * 2 + classes.phase(n));
      std::sort(group.begin(), group.end());
      if (group[0] & 1)
         for (unsigned& lit : group) lit ^= 1;
      _groups.push_back(std::move(group));
   }
   std::sort(_groups.begin(), _groups.end(),
             [](const IdList& a, const IdList& b) { return a[0] < b[0]; });

   _groupOf.assign(netlist.numIds(), kNoGroup);
   _inverted.assign(netlist.numIds(), 0);
   for (std::size_t g = 0; g < _groups.size(); ++g)
      for (unsigned lit : _groups[g]) {
         _groupOf[lit / 2]  = unsigned(g);
         _inverted[lit / 2] = char(lit & 1);
      }
}

void SimState::clearGroups()
{
   _groups.clear();
   _groupOf.clear();
   _inverted.clear();
   _haveGroups = false;
}
