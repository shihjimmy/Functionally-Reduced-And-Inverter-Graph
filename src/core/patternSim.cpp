/****************************************************************************
  FileName     [ patternSim.cpp ]
  PackageName  [ core ]
  Synopsis     [ PatternSim: bit-parallel simulation of a FlatAig ]
****************************************************************************/

#include "patternSim.h"

namespace core {

namespace {

// The width is a template parameter for the widths that matter, so that the
// compiler can unroll the inner loop and use vector instructions.
template <std::size_t kWidth>
inline void evalAnd(Word* value, std::size_t width, Node n, Lit a, Lit b)
{
   const std::size_t w = kWidth ? kWidth : width;
   const Word* __restrict x = value + nodeOf(a) * w;
   const Word* __restrict y = value + nodeOf(b) * w;
   Word* __restrict out = value + n * w;
   const Word mx = maskOf(isInverted(a)), my = maskOf(isInverted(b));
   for (std::size_t k = 0; k < w; ++k) out[k] = (x[k] ^ mx) & (y[k] ^ my);
}

template <std::size_t kWidth>
void runAll(const FlatAig& aig, Word* value, std::size_t width)
{
   for (Node n = 1, end = Node(aig.size()); n < end; ++n)
      if (aig.isAnd(n)) evalAnd<kWidth>(value, width, n, aig.in0(n), aig.in1(n));
}

template <std::size_t kWidth>
void runSome(const FlatAig& aig, Word* value, std::size_t width, const std::vector<Node>& order)
{
   for (Node n : order) evalAnd<kWidth>(value, width, n, aig.in0(n), aig.in1(n));
}

} // namespace

PatternSim::PatternSim(const FlatAig& aig, std::size_t width)
   : _aig(aig), _width(width), _value(aig.size() * width, 0) {}

void PatternSim::run()
{
   if      (_width == 1) runAll<1>(_aig, _value.data(), 1);
   else if (_width == 8) runAll<8>(_aig, _value.data(), 8);
   else                  runAll<0>(_aig, _value.data(), _width);
}

void PatternSim::run(const std::vector<Node>& order)
{
   if      (_width == 1) runSome<1>(_aig, _value.data(), 1, order);
   else if (_width == 8) runSome<8>(_aig, _value.data(), 8, order);
   else                  runSome<0>(_aig, _value.data(), _width, order);
}

} // namespace core
