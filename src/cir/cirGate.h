/****************************************************************************
  FileName     [ cirGate.h ]
  PackageName  [ cir ]
  Synopsis     [ The gates of a netlist, and the edges between them ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#ifndef CIR_GATE_H
#define CIR_GATE_H

#include <cassert>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <utility>

#include "cirDef.h"

// An edge: "this gate's output, possibly inverted".
//
// It is built only from a gate pointer, never from an integer, and it is a
// value: ~e and e ^ inv give a new edge.  The inversion flag is kept in the
// lowest bit of the pointer, which is always 0 because gates are aligned, so
// an edge is 8 bytes.  Nothing outside this class sees that trick.
class CirGateV
{
public:
   CirGateV() = default;                                    // the null edge
   explicit CirGateV(CirGate* g, bool inv = false)
      : _bits(reinterpret_cast<std::uintptr_t>(g) | (inv ? INV_BIT : 0)) {}

   CirGate* gate() const { return reinterpret_cast<CirGate*>(_bits & ~INV_BIT); }
   bool isInv() const { return (_bits & INV_BIT) != 0; }
   bool isFloat() const;                                     // driven by an UNDEF gate
   unsigned gateId() const;
   unsigned litId() const;                                   // 2 * gateId + isInv

   CirGateV operator~() const { CirGateV e; e._bits = _bits ^ INV_BIT; return e; }
   CirGateV operator^(bool inv) const { return inv ? ~*this : *this; }
   explicit operator bool() const { return _bits != 0; }    // not the null edge

   bool operator==(const CirGateV& e) const { return _bits == e._bits; }
   bool operator!=(const CirGateV& e) const { return _bits != e._bits; }
   std::uintptr_t bits() const { return _bits; }            // for hashing only

   // "!5", or "*!5" if gate 5 is undefined.
   friend std::ostream& operator << (std::ostream&, const CirGateV&);

private:
   static constexpr std::uintptr_t INV_BIT = 1;
   std::uintptr_t _bits = 0;
};

// A gate knows its ID, its type and its fanins: the structure of the circuit
// and nothing else.  What an algorithm finds out about gates (simulation
// values, FEC groups, visited marks) belongs to that algorithm, in a table
// indexed by gate ID.
class CirGate
{
public:
   virtual ~CirGate() = default;
   CirGate(const CirGate&) = delete;                 // a gate has one address: edges point to it
   CirGate& operator=(const CirGate&) = delete;

   unsigned getGid() const { return _gid; }
   unsigned getLineNo() const { return _lineNo; }    // 0: not defined in the file

   GateType type() const { return _type; }
   const char* typeName() const { return gateTypeName(_type); }
   bool isPi() const    { return _type == GateType::Pi; }
   bool isPo() const    { return _type == GateType::Po; }
   bool isAig() const   { return _type == GateType::Aig; }
   bool isConst() const { return _type == GateType::Const; }
   bool isUndef() const { return _type == GateType::Undef; }
   // This gate as an AIG gate, or nullptr if it is another type.
   CirAigGate* asAig();
   const CirAigGate* asAig() const;

   // --- What differs between the types ---
   virtual unsigned numFanins() const { return 0; }          // PO: 1, AIG: 2
   virtual CirGateV fanin([[maybe_unused]] unsigned i) const { assert(false); return CirGateV(); }
   // The first fanin driven by "oldDriver" gets "newDriver" instead, keeping
   // its own inversion.
   virtual void replaceFanin([[maybe_unused]] const CirGate* oldDriver,
                             [[maybe_unused]] CirGateV newDriver) { assert(false); }
   virtual const std::string& getName() const;               // "" if none
   // One line of CIRPrint -Netlist.
   virtual void printGate(std::ostream& os) const;

protected:
   CirGate(GateType t, unsigned id, unsigned lineNo) : _gid(id), _lineNo(lineNo), _type(t) {}

private:
   const unsigned  _gid;
   const unsigned  _lineNo;
   const GateType  _type;
};

class CirPiGate final : public CirGate
{
public:
   CirPiGate(unsigned id, unsigned lineNo) : CirGate(GateType::Pi, id, lineNo) {}

   void setName(std::string s) { _name = std::move(s); }
   const std::string& getName() const override { return _name; }
   void printGate(std::ostream& os) const override;

private:
   std::string _name;
};

class CirPoGate final : public CirGate
{
public:
   CirPoGate(unsigned id, unsigned lineNo) : CirGate(GateType::Po, id, lineNo) {}

   CirGateV in0() const { return _in0; }
   void setIn0(CirGateV e) { _in0 = e; }
   unsigned numFanins() const override { return 1; }
   CirGateV fanin([[maybe_unused]] unsigned i) const override { assert(i == 0); return _in0; }
   void replaceFanin(const CirGate*, CirGateV newDriver) override { _in0 = newDriver ^ _in0.isInv(); }
   void setName(std::string s) { _name = std::move(s); }
   const std::string& getName() const override { return _name; }
   void printGate(std::ostream& os) const override;

private:
   CirGateV    _in0;
   std::string _name;
};

class CirAigGate final : public CirGate
{
public:
   CirAigGate(unsigned id, unsigned lineNo) : CirGate(GateType::Aig, id, lineNo) {}

   CirGateV in0() const { return _in0; }
   CirGateV in1() const { return _in1; }
   void setIn0(CirGateV e) { _in0 = e; }
   void setIn1(CirGateV e) { _in1 = e; }
   unsigned numFanins() const override { return 2; }
   CirGateV fanin(unsigned i) const override { assert(i < 2); return i == 0 ? _in0 : _in1; }
   void replaceFanin(const CirGate* oldDriver, CirGateV newDriver) override {
      CirGateV& e = (_in0.gate() == oldDriver) ? _in0 : _in1;
      assert(e.gate() == oldDriver);
      e = newDriver ^ e.isInv();
   }
   void printGate(std::ostream& os) const override;

private:
   CirGateV _in0, _in1;
};

class CirConstGate final : public CirGate       // constant 0, always gate 0
{
public:
   CirConstGate() : CirGate(GateType::Const, 0, 0) {}
};

class CirUndefGate final : public CirGate       // used as a fanin, never defined
{
public:
   explicit CirUndefGate(unsigned id) : CirGate(GateType::Undef, id, 0) {}
};

static_assert(alignof(CirGate) >= 2, "CirGateV needs gate addresses with bit 0 free");

inline CirAigGate* CirGate::asAig() {
   return isAig() ? static_cast<CirAigGate*>(this) : nullptr; }
inline const CirAigGate* CirGate::asAig() const {
   return isAig() ? static_cast<const CirAigGate*>(this) : nullptr; }

inline bool CirGateV::isFloat() const { return gate()->isUndef(); }
inline unsigned CirGateV::gateId() const { return gate()->getGid(); }
inline unsigned CirGateV::litId() const { return gateId() * 2 + (isInv() ? 1 : 0); }

#endif // CIR_GATE_H
