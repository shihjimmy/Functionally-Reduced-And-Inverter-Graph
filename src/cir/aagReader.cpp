/****************************************************************************
  FileName     [ aagReader.cpp ]
  PackageName  [ cir ]
  Synopsis     [ Reading an ASCII AIGER file ]
  Author       [ Chung-Yang (Ric) Huang ]
  Copyright    [ Copyleft(c) 2008-present LaDs(III), GIEE, NTU, Taiwan ]
****************************************************************************/

#include "aagReader.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <cstring>
#include <iostream>
#include <iterator>
#include <string>

using std::cerr;
using std::endl;
using std::string;

namespace {

enum CirParseError {
   EXTRA_SPACE,
   MISSING_SPACE,
   ILLEGAL_WSPACE,
   ILLEGAL_NUM,
   ILLEGAL_IDENTIFIER,
   ILLEGAL_SYMBOL_TYPE,
   ILLEGAL_SYMBOL_NAME,
   MISSING_NUM,
   MISSING_IDENTIFIER,
   MISSING_NEWLINE,
   MISSING_DEF,
   CANNOT_INVERTED,
   MAX_LIT_ID,
   REDEF_GATE,
   REDEF_SYMBOLIC_NAME,
   REDEF_CONST,
   NUM_TOO_SMALL,
   NUM_TOO_BIG,

   DUMMY_END
};


// The specification's reference program reads lines into a 1024-character
// buffer; over-long lines must give the same messages, so the limit stays.
constexpr size_t kLineSize = 1024;

// Hands out the lines of a text the way istream::getline(buf, size) does,
// including what happens at the end of the text and on an over-long line.
class LineSource
{
public:
   explicit LineSource(std::string_view text) : _rest(text) {}

   // True once a read has reached the end of the text (even if it got a line).
   bool atEnd() const { return _atEnd; }

   void getLine(char* buf, size_t size) {
      buf[0] = 0;
      if (_atEnd || _failed) return;
      const std::string_view window = _rest.substr(0, size - 1);
      const size_t newline = window.find('\n');
      const size_t length = std::min(newline, window.size());
      std::memcpy(buf, window.data(), length);
      buf[length] = 0;
      _rest.remove_prefix(length);
      if (_rest.empty()) _atEnd = true;
      else if (_rest.front() == '\n') _rest.remove_prefix(1);
      else _failed = true;                 // the line does not fit
   }

private:
   std::string_view _rest;
   bool             _atEnd = false, _failed = false;
};

// Where the parser is, and the details of the next error message.
struct Lexer
{
   unsigned lineNo = 0;      // 0-based; messages print lineNo + 1
   unsigned colNo  = 0;      // 0-based; messages print colNo + 1
   char     buf[kLineSize];  // the current line
   string   errMsg;          // details for parseError()
   int      errInt = 0;
   const CirGate* errGate = nullptr;


   bool
   parseError(CirParseError err)
   {
      switch (err) {
         case EXTRA_SPACE:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Extra space character is detected!!" << endl;
            break;
         case MISSING_SPACE:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Missing space character!!" << endl;
            break;
         case ILLEGAL_WSPACE: // for non-space white space character
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Illegal white space char(" << errInt
                 << ") is detected!!" << endl;
            break;
         case ILLEGAL_NUM:
            cerr << "[ERROR] Line " << lineNo+1 << ": Illegal "
                 << errMsg << "!!" << endl;
            break;
         case ILLEGAL_IDENTIFIER:
            cerr << "[ERROR] Line " << lineNo+1 << ": Illegal identifier \""
                 << errMsg << "\"!!" << endl;
            break;
         case ILLEGAL_SYMBOL_TYPE:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Illegal symbol type (" << errMsg << ")!!" << endl;
            break;
         case ILLEGAL_SYMBOL_NAME:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Symbolic name contains un-printable char(" << errInt
                 << ")!!" << endl;
            break;
         case MISSING_NUM:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Missing " << errMsg << "!!" << endl;
            break;
         case MISSING_IDENTIFIER:
            cerr << "[ERROR] Line " << lineNo+1 << ": Missing \""
                 << errMsg << "\"!!" << endl;
            break;
         case MISSING_NEWLINE:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": A new line is expected here!!" << endl;
            break;
         case MISSING_DEF:
            cerr << "[ERROR] Line " << lineNo+1 << ": Missing " << errMsg
                 << " definition!!" << endl;
            break;
         case CANNOT_INVERTED:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": " << errMsg << " " << errInt << "(" << errInt/2
                 << ") cannot be inverted!!" << endl;
            break;
         case MAX_LIT_ID:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Literal \"" << errInt << "\" exceeds maximum valid ID!!"
                 << endl;
            break;
         case REDEF_GATE:
            cerr << "[ERROR] Line " << lineNo+1 << ": Literal \"" << errInt
                 << "\" is redefined, previously defined as "
                 << errGate->typeName() << " in line " << errGate->getLineNo()
                 << "!!" << endl;
            break;
         case REDEF_SYMBOLIC_NAME:
            cerr << "[ERROR] Line " << lineNo+1 << ": Symbolic name for \""
                 << errMsg << errInt << "\" is redefined!!" << endl;
            break;
         case REDEF_CONST:
            cerr << "[ERROR] Line " << lineNo+1 << ", Col " << colNo+1
                 << ": Cannot redefine constant (" << errInt << ")!!" << endl;
            break;
         case NUM_TOO_SMALL:
            cerr << "[ERROR] Line " << lineNo+1 << ": " << errMsg
                 << " is too small (" << errInt << ")!!" << endl;
            break;
         case NUM_TOO_BIG:
            cerr << "[ERROR] Line " << lineNo+1 << ": " << errMsg
                 << " is too big (" << errInt << ")!!" << endl;
            break;
         default: break;
      }
      return false;
   }

   void
   getErrorToken(char *tmp)
   {
      assert(!isspace(*tmp));
      char *end = tmp;
      while ((*(++end) != 0) && !isspace(*end));
      *end = 0;
      errMsg = tmp;
   }

   // Read the number until space character is encountered.
   // If any non-digit or non-space char is encountered, return false.
   // In the end, colNo will point to the non-digit character.
   bool
   getUint(unsigned& num, const char* what, const char* suffix = "")
   {
      if (buf[colNo] == 0) {
         errMsg = string(what) + suffix; return parseError(MISSING_NUM); }
      assert(!isspace(buf[colNo]));
      char *tmp = buf + colNo;
      num = 0;
      do {
         if (!isdigit(buf[colNo])) {
            getErrorToken(tmp);
            errMsg = string(what) + suffix + "(" + errMsg + ")";
            return parseError(ILLEGAL_NUM);
         }
         num *= 10;
         num += unsigned(buf[colNo] - '0');
         if (buf[++colNo] == 0 || isspace(buf[colNo])) break;
      } while (!isspace(buf[colNo]));
      return true;
   }

   // colNo will be updated!!
   // Check if tmp contains identifier.
   // However, does not check if tmp contains extra char.
   bool checkIdentifier(const char* identifier)
   {
      char *tmp = buf + colNo;
      if (*tmp == 0) {
         errMsg = identifier; return parseError(MISSING_IDENTIFIER);
      }
      for (int i = 0, len = strlen(identifier); i < len; ++i, ++colNo)
         if (buf[colNo] == 0 || buf[colNo] != identifier[i]) {
            getErrorToken(tmp); return parseError(ILLEGAL_IDENTIFIER); }
      return true;
   }

   // If leadSpace == true, the first char is a space. <== colNo will ++
   // The followed char cannot be any white space char.
   // Make sure buf[colNo] != 0 (after the leading WS)
   bool checkWS(bool leadSpace)
   {
      if (leadSpace) {
         if (buf[colNo] == 0 || buf[colNo] != ' ')
            return parseError(MISSING_SPACE);
         ++colNo;
      }
      if (buf[colNo] == ' ') return parseError(EXTRA_SPACE);
      if (isspace(buf[colNo])) {
         errInt = int(buf[colNo]); return parseError(ILLEGAL_WSPACE); }
      return true;
   }
};

// One parser per file.  Gates may refer to gates that are defined later in
// the file, so reading has two phases: first create all gates and remember
// the fanin literals, then connect them.
class AagParser
{
public:
   explicit AagParser(std::string_view text) : _source(text) {}
   std::unique_ptr<Netlist> parse();

private:
   // The header line "aag M I L O A".
   struct Header { unsigned maxVar = 0, numPi = 0, numLatch = 0, numPo = 0, numAig = 0; };

   bool parseHeader();
   bool parseInput();
   bool parseOutput();
   bool parseAig();
   bool parseSymbol();
   bool parseComment();
   bool checkId(unsigned& litId, const char* what);
   bool checkNewVariable(unsigned& litId, const char* what);
   void connectAll();

   LineSource               _source;
   Lexer                    _lx;
   Header                   _header;
   std::unique_ptr<Netlist> _netlist;
   std::vector<std::array<unsigned, 2>> _aigFanins;   // literals; index: gate ID
   std::vector<unsigned>    _poFanin;                 // literals; index: PO index
};

std::unique_ptr<Netlist> AagParser::parse()
{
   if (!parseHeader() || !parseInput() || !parseOutput() || !parseAig() ||
       !parseSymbol() || !parseComment()) return nullptr;
   connectAll();
   return std::move(_netlist);
}

bool
AagParser::parseHeader()
{
   assert (_lx.lineNo == 0 && _lx.colNo == 0);
   _source.getLine(_lx.buf, kLineSize);

   // aag M I L O A
   const int aagLength = 3;
   if (!_lx.checkWS(false)) return false;
   if (!_lx.checkIdentifier("aag")) return false;

   const char* const portStr[5] = { "number of variables", "number of PIs",
                  "number of latches", "number of POs", "number of AIGs" };
   // Need to check 0; otherwise _lx.getErrorToken(_lx.buf) will seg fault
   if (_lx.buf[aagLength] == 0) {
      _lx.errMsg = portStr[0]; return _lx.parseError(MISSING_NUM); }
   // Take care "aagkk", but not "aag3", nor "aag<tab>"
   if (!isspace(_lx.buf[aagLength]) && !isdigit(_lx.buf[aagLength])) {
      _lx.getErrorToken(_lx.buf); return _lx.parseError(ILLEGAL_IDENTIFIER); }

   _lx.colNo = aagLength;
   unsigned* const fields[] = { &_header.maxVar, &_header.numPi, &_header.numLatch,
                                &_header.numPo, &_header.numAig };
   for (size_t i = 0; i < std::size(fields); ++i) {
      if (_lx.buf[_lx.colNo] == 0) {
         _lx.errMsg = portStr[i]; return _lx.parseError(MISSING_NUM); }
      if (!_lx.checkWS(true)) return false;
      if (!_lx.getUint(*fields[i], portStr[i])) return false;
   }
   if (_lx.buf[_lx.colNo] != 0) return _lx.parseError(MISSING_NEWLINE);

   // Check numbers
   // M must >= I + L + A
   if (_header.maxVar < _header.numPi + _header.numLatch + _header.numAig) {
      _lx.errMsg = "Number of variables"; _lx.errInt = _header.maxVar;
      return _lx.parseError(NUM_TOO_SMALL);
   }
   // L must = 0
   if (_header.numLatch != 0) {
      _lx.errMsg = "latches"; return _lx.parseError(ILLEGAL_NUM);
   }

   _netlist = std::make_unique<Netlist>(_header.maxVar, _header.numPi, _header.numPo);
   return true;
}

bool AagParser::parseInput()
{
   for (size_t i = 0, n = _header.numPi; i < n; ++i) {
      ++_lx.lineNo; _lx.colNo = 0;
      _source.getLine(_lx.buf, kLineSize);
      if (_source.atEnd()) { _lx.errMsg = "PI"; return _lx.parseError(MISSING_DEF); }
      if (!_lx.checkWS(false)) return false;
      unsigned litId;
      if (!checkNewVariable(litId, "PI")) return false;
      _netlist->addPi(i, litId / 2, _lx.lineNo + 1);
      if (_lx.buf[_lx.colNo] != 0) return _lx.parseError(MISSING_NEWLINE);
   }

   return true;
}

bool AagParser::parseOutput()
{
   _poFanin.reserve(_header.numPo);
   for (size_t i = 0, n = _header.numPo; i < n; ++i) {
      ++_lx.lineNo; _lx.colNo = 0;
      _source.getLine(_lx.buf, kLineSize);
      if (_source.atEnd()) { _lx.errMsg = "PO"; return _lx.parseError(MISSING_DEF); }
      if (!_lx.checkWS(false)) return false;
      unsigned litId;
      if (!checkId(litId, "PO")) return false;
      _netlist->addPo(i, _lx.lineNo + 1);
      _poFanin.push_back(litId);
      if (_lx.buf[_lx.colNo] != 0) return _lx.parseError(MISSING_NEWLINE);
   }

   return true;
}

bool AagParser::parseAig()
{
   _aigFanins.assign(_header.maxVar + 1, {});
   for (size_t i = 0, n = _header.numAig; i < n; ++i) {
      ++_lx.lineNo; _lx.colNo = 0;
      _source.getLine(_lx.buf, kLineSize);
      if (_source.atEnd()) { _lx.errMsg = "AIG"; return _lx.parseError(MISSING_DEF); }
      if (!_lx.checkWS(false)) return false;
      unsigned litId;
      if (!checkNewVariable(litId, "AIG gate")) return false;
      _netlist->addAig(litId / 2, _lx.lineNo + 1);
      for (unsigned& in : _aigFanins[litId / 2]) {
         if (!_lx.checkWS(true)) return false;
         if (!checkId(in, "AIG input")) return false;
      }
      if (_lx.buf[_lx.colNo] != 0) return _lx.parseError(MISSING_NEWLINE);
   }
   return true;
}

bool AagParser::parseSymbol()
{
   while (1) {
      // Read in next line!!
      ++_lx.lineNo; _lx.colNo = 0;
      _source.getLine(_lx.buf, kLineSize);
      if (_source.atEnd()) return true;
      char type = _lx.buf[_lx.colNo];
      if (type == 'i' || type == 'l' || type == 'o') {
         ++_lx.colNo;
         if (!_lx.checkWS(false)) return false;
         unsigned portId;
         if (!_lx.getUint(portId, "symbol index")) return false;
         if (_lx.buf[_lx.colNo] == 0) {
            _lx.errMsg = "symbolic name"; return _lx.parseError(MISSING_IDENTIFIER); }
         if (_lx.buf[_lx.colNo] == ' ') {
            if (_lx.buf[++_lx.colNo] == 0) {
               _lx.errMsg = "symbolic name";
               return _lx.parseError(MISSING_IDENTIFIER);
            }
         }
         else 
            return _lx.parseError(MISSING_SPACE);
         char *str = _lx.buf + _lx.colNo;
         for (; _lx.buf[_lx.colNo] != 0; ++_lx.colNo) {
            if (!isprint(_lx.buf[_lx.colNo])) {
               _lx.errInt = int(_lx.buf[_lx.colNo]);
               return _lx.parseError(ILLEGAL_SYMBOL_NAME);
            }
         }
         if (type == 'i') {
            if (portId >= _header.numPi) {
               _lx.errMsg = "PI index"; _lx.errInt = portId;
               return _lx.parseError(NUM_TOO_BIG);
            }
            CirPiGate *pi = _netlist->pis()[portId];
            if (!pi->getName().empty()) {
               _lx.errMsg = "i"; _lx.errInt = portId;
               return _lx.parseError(REDEF_SYMBOLIC_NAME);
            }
            pi->setName(str);
         }
         else { // if (type == 'o')
            assert(type == 'o');
            if (portId >= _header.numPo) {
               _lx.errMsg = "PO index"; _lx.errInt = portId;
               return _lx.parseError(NUM_TOO_BIG);
            }
            CirPoGate *po = _netlist->pos()[portId];
            if (!po->getName().empty()) {
               _lx.errMsg = "o"; _lx.errInt = portId;
               return _lx.parseError(REDEF_SYMBOLIC_NAME);
            }
            po->setName(str);
         }
      }
      else if (type == 'c') return true;
      else if (type == ' ') return _lx.parseError(EXTRA_SPACE);
      else if (isspace(type)) {
         _lx.errInt = int(type); return _lx.parseError(ILLEGAL_WSPACE); }
      else {
         _lx.errMsg.resize(1); _lx.errMsg[0] = type;
         return _lx.parseError(ILLEGAL_SYMBOL_TYPE);
      }
   }
   return true;
}

bool AagParser::parseComment() 
{
   // The first comment line should have been read
   if (_source.atEnd()) return true;
   char type = _lx.buf[_lx.colNo];
   assert(type == 'c');
   if (_lx.buf[++_lx.colNo] != 0) return _lx.parseError(MISSING_NEWLINE);

   return true; 
}

bool AagParser::checkId(unsigned& litId, const char* what)
{
   const unsigned oldColNo = _lx.colNo;
   if (!_lx.getUint(litId, what, " literal ID")) return false;
   if (litId/2 > _header.maxVar) {
      _lx.errInt = litId; _lx.colNo = oldColNo; return _lx.parseError(MAX_LIT_ID);
   }
   return true;
}

// The literal that defines a PI or an AIG gate: not constant, not inverted,
// not defined before.
bool AagParser::checkNewVariable(unsigned& litId, const char* what)
{
   const unsigned oldColNo = _lx.colNo;
   if (!checkId(litId, what)) return false;
   const CirGate* const defined = _netlist->gate(litId / 2);
   if (litId >= 2 && litId % 2 == 0 && !defined) return true;

   _lx.errMsg = what; _lx.errInt = litId; _lx.errGate = defined; _lx.colNo = oldColNo;
   return _lx.parseError(litId < 2 ? REDEF_CONST : litId % 2 != 0 ? CANNOT_INVERTED : REDEF_GATE);
}

// Gates are connected in ID order; that is the order CIRGate -FANOut shows.
void AagParser::connectAll()
{
   for (unsigned id = 1; id <= _header.maxVar; ++id) {
      CirGate* const g = _netlist->gate(id);
      if (CirAigGate* const aig = g ? g->asAig() : nullptr) {
         const CirGateV in0 = _netlist->edgeForLiteral(_aigFanins[id][0]);
         const CirGateV in1 = _netlist->edgeForLiteral(_aigFanins[id][1]);
         _netlist->connect(aig, in0, in1);
      }
   }
   for (size_t i = 0; i < _poFanin.size(); ++i)
      _netlist->connect(_netlist->pos()[i], _netlist->edgeForLiteral(_poFanin[i]));
   _netlist->commit();
}

} // namespace

std::unique_ptr<Netlist> readAag(std::string_view text)
{
   return AagParser(text).parse();
}
