// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bsdl.h"

#include "bits.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

namespace properprobe {
namespace {

// Plain ASCII, so files in Latin-1 or with stray bytes do not matter.
bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
bool isWord(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
char up(char c) { return (c >= 'a' && c <= 'z') ? char(c - 32) : c; }
std::string upper(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), up);
    return s;
}

struct Token {
    enum Kind { Word, String, Punct, End } kind = End;
    std::string text; // words are upper case
    int line = 0;
};

[[noreturn]] void fail(int line, const std::string &msg)
{
    throw BsdlError("line " + std::to_string(line) + ": " + msg);
}

int toInt(const std::string &s, int line)
{
    if (s.empty() || s.size() > 7 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
        fail(line, "expected a number, got '" + s + "'");
    return std::stoi(s);
}

std::vector<Token> tokenize(const std::string &t)
{
    std::vector<Token> out;
    int line = 1;
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\n') {
            ++line;
            ++i;
        } else if (isSpace(c)) {
            ++i;
        } else if (c == '-' && i + 1 < t.size() && t[i + 1] == '-') {
            while (i < t.size() && t[i] != '\n')
                ++i;
        } else if (c == '"') {
            const size_t end = t.find_first_of("\"\n", i + 1);
            if (end == std::string::npos || t[end] == '\n')
                fail(line, "unterminated string");
            out.push_back({Token::String, t.substr(i + 1, end - i - 1), line});
            i = end + 1;
        } else if (isWord(c)) {
            size_t e = i;
            while (e < t.size() && (isWord(t[e]) || t[e] == '.'))
                ++e;
            out.push_back({Token::Word, upper(t.substr(i, e - i)), line});
            i = e;
        } else {
            if (c == ':' && i + 1 < t.size() && t[i + 1] == '=') {
                out.push_back({Token::Punct, ":=", line});
                i += 2;
            } else {
                out.push_back({Token::Punct, std::string(1, c), line});
                ++i;
            }
        }
    }
    out.push_back({Token::End, "", line});
    return out;
}

// Reads the small languages inside BSDL strings.
class StringScanner {
public:
    StringScanner(const std::string &s, int line) : s_(s), line_(line) {}
    bool atEnd()
    {
        skip();
        return i_ >= s_.size();
    }
    bool accept(char c)
    {
        skip();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    void expect(char c)
    {
        if (!accept(c))
            fail(line_, std::string("expected '") + c + "' near '" + s_.substr(i_, 20) + "'");
    }
    std::string word(const char *extra = "")
    {
        skip();
        const size_t b = i_;
        while (i_ < s_.size() && (isWord(s_[i_]) || std::string(extra).find(s_[i_]) != std::string::npos))
            ++i_;
        if (b == i_)
            fail(line_, "expected a name near '" + s_.substr(i_, 20) + "'");
        return upper(s_.substr(b, i_ - b));
    }
    // NAME or NAME(3)
    std::string portName()
    {
        std::string n = word();
        if (accept('(')) {
            n += "(" + std::to_string(toInt(word(), line_)) + ")";
            expect(')');
        }
        return n;
    }

private:
    void skip()
    {
        while (i_ < s_.size() && isSpace(s_[i_]))
            ++i_;
    }
    const std::string &s_;
    int line_;
    size_t i_ = 0;
};

class Parser {
public:
    explicit Parser(std::vector<Token> t) : t_(std::move(t)) {}

    Bsdl parse()
    {
        while (peek().kind != Token::End && peek().text != "ENTITY")
            ++p_;
        if (peek().kind == Token::End)
            throw BsdlError("no entity found, not a BSDL file");
        ++p_;
        b_.entity = word();
        expect("IS");
        while (true) {
            const Token &k = peek();
            if (k.kind == Token::End)
                fail(k.line, "unexpected end of file inside entity");
            if (k.kind == Token::Word && k.text == "END")
                break;
            if (k.kind == Token::Word && k.text == "GENERIC")
                generic();
            else if (k.kind == Token::Word && k.text == "PORT")
                portList();
            else if (k.kind == Token::Word && k.text == "CONSTANT")
                constant();
            else if (k.kind == Token::Word && k.text == "ATTRIBUTE")
                attribute();
            else
                skipStatement();
        }
        validate();
        return std::move(b_);
    }

private:
    const Token &peek() const { return t_[p_]; }
    Token next()
    {
        Token k = t_[p_];
        if (k.kind != Token::End)
            ++p_;
        return k;
    }
    bool accept(const char *s)
    {
        if (peek().kind != Token::String && peek().text == s && peek().kind != Token::End) {
            ++p_;
            return true;
        }
        return false;
    }
    void expect(const char *s)
    {
        if (!accept(s))
            fail(peek().line, std::string("expected '") + s + "', got '" + peek().text + "'");
    }
    std::string word()
    {
        if (peek().kind != Token::Word)
            fail(peek().line, "expected a name, got '" + peek().text + "'");
        return next().text;
    }
    void skipStatement()
    {
        while (peek().kind != Token::End && !accept(";"))
            ++p_;
    }
    std::string stringExpr()
    {
        std::string s;
        do {
            if (peek().kind != Token::String)
                fail(peek().line, "expected a string, got '" + peek().text + "'");
            s += next().text;
        } while (accept("&"));
        return s;
    }

    void generic()
    {
        // generic (PHYSICAL_PIN_MAP : string := "TQFP100");
        while (peek().kind != Token::End && !accept(";")) {
            if (accept(":=") && peek().kind == Token::String)
                b_.defaultPackage = upper(peek().text);
            else
                next(); // stays at the end of the file
        }
    }

    void portList()
    {
        ++p_;
        expect("(");
        while (!accept(")")) {
            std::vector<std::string> names;
            do
                names.push_back(word());
            while (accept(","));
            expect(":");
            const int line = peek().line;
            const std::string mode = word();
            PortMode m;
            if (mode == "IN") m = PortMode::In;
            else if (mode == "OUT") m = PortMode::Out;
            else if (mode == "INOUT") m = PortMode::InOut;
            else if (mode == "BUFFER") m = PortMode::Buffer;
            else if (mode == "LINKAGE") m = PortMode::Linkage;
            else fail(line, "unknown port mode '" + mode + "'");
            const std::string type = word();
            if (type == "BIT_VECTOR") {
                expect("(");
                const int from = number();
                const bool down = peek().text == "DOWNTO";
                if (!down && peek().text != "TO")
                    fail(peek().line, "expected TO or DOWNTO");
                ++p_;
                const int to = number();
                expect(")");
                if ((down ? from - to : to - from) < 0 || std::abs(to - from) > 100000)
                    fail(line, "bad vector range");
                for (const auto &n : names) {
                    ranges_[n] = {from, to};
                    for (int i = from;; i += down ? -1 : 1) {
                        addPort(n + "(" + std::to_string(i) + ")", m, line);
                        if (i == to)
                            break;
                    }
                }
            } else {
                for (const auto &n : names)
                    addPort(n, m, line);
            }
            if (!accept(";") && peek().text != ")")
                fail(peek().line, "expected ';' or ')' in port list");
        }
        expect(";");
    }
    void addPort(const std::string &n, PortMode m, int line)
    {
        if (!portIndex_.emplace(n, b_.ports.size()).second)
            fail(line, "port '" + n + "' declared twice");
        b_.ports.push_back({n, m});
    }
    int number()
    {
        const int line = peek().line;
        return toInt(word(), line);
    }

    void constant()
    {
        ++p_;
        const std::string name = word();
        expect(":");
        if (peek().text != "PIN_MAP_STRING")
            return skipStatement();
        ++p_;
        expect(":=");
        const int line = peek().line;
        const std::string s = stringExpr();
        expect(";");

        auto &map = b_.packages[name];
        StringScanner in(s, line);
        while (!in.atEnd()) {
            const std::string port = in.portName();
            in.expect(':');
            std::vector<std::string> pins;
            if (in.accept('(')) {
                do
                    pins.push_back(in.word());
                while (in.accept(','));
                in.expect(')');
            } else {
                pins.push_back(in.word());
            }
            const auto r = ranges_.find(port);
            if (r == ranges_.end()) {
                map[port] = pins;
            } else {
                const auto [from, to] = r->second;
                if (pins.size() != size_t(std::abs(to - from)) + 1)
                    fail(line, "pin map of '" + port + "' does not fit its vector range");
                const int step = to >= from ? 1 : -1;
                for (size_t i = 0; i < pins.size(); ++i)
                    map[port + "(" + std::to_string(from + int(i) * step) + ")"] = {pins[i]};
            }
            if (!in.accept(','))
                break;
        }
        if (!in.atEnd())
            fail(line, "unexpected text in pin map '" + name + "'");
    }

    void attribute()
    {
        ++p_;
        const std::string name = word();
        if (!accept("OF"))
            return skipStatement();
        while (peek().kind != Token::End && peek().text != "IS" && peek().text != ";")
            ++p_;
        if (!accept("IS"))
            return skipStatement();
        const int line = peek().line;
        if (name == "INSTRUCTION_LENGTH") {
            b_.irLength = number();
        } else if (name == "BOUNDARY_LENGTH") {
            b_.boundaryLength = number();
        } else if (name == "INSTRUCTION_CAPTURE") {
            b_.irCapture = pattern(stringExpr(), line);
        } else if (name == "IDCODE_REGISTER") {
            std::stringstream ss(stringExpr());
            for (std::string one; std::getline(ss, one, ',');) {
                const std::string p = pattern(one, line);
                if (p.size() == 32)
                    b_.idcodes.push_back(p);
                else if (!p.empty())
                    b_.warnings.push_back("IDCODE_REGISTER is not 32 bits long, ignored");
            }
        } else if (name == "INSTRUCTION_OPCODE") {
            const std::string s = stringExpr();
            StringScanner in(s, line);
            while (!in.atEnd()) {
                const std::string instr = in.word("/");
                in.expect('(');
                auto &codes = b_.opcodes[instr];
                do
                    codes.push_back(pattern(in.word(), line));
                while (in.accept(','));
                in.expect(')');
                if (!in.accept(','))
                    break;
            }
            if (!in.atEnd())
                fail(line, "unexpected text in INSTRUCTION_OPCODE");
        } else if (name == "BOUNDARY_REGISTER") {
            boundary(stringExpr(), line);
        } else if (name == "COMPLIANCE_PATTERNS") {
            b_.warnings.push_back("device needs compliance pins set for JTAG: " + stringExpr());
        }
        skipStatement();
    }

    static std::string pattern(const std::string &s, int line)
    {
        std::string out;
        for (char c : s) {
            c = up(c);
            if (c == '0' || c == '1' || c == 'X')
                out += c;
            else if (!isSpace(c) && c != '_')
                fail(line, std::string("unexpected '") + c + "' in bit pattern");
        }
        return out;
    }

    void boundary(const std::string &s, int line)
    {
        StringScanner in(s, line);
        while (!in.atEnd()) {
            const int num = toInt(in.word(), line);
            const std::string where = "boundary cell " + std::to_string(num) + ": ";
            Cell c;
            in.expect('(');
            c.type = in.word();
            in.expect(',');
            if (!in.accept('*'))
                c.port = in.portName();
            in.expect(',');
            c.function = function(in.word(), line, where);
            in.expect(',');
            const std::string safe = in.word();
            if (safe != "0" && safe != "1" && safe != "X")
                fail(line, where + "bad safe value '" + safe + "'");
            c.safe = safe[0];
            if (in.accept(',')) {
                c.controlCell = toInt(in.word(), line);
                in.expect(',');
                const std::string dis = in.word();
                if (dis != "0" && dis != "1")
                    fail(line, where + "bad disable value '" + dis + "'");
                c.disableValue = dis == "1";
                in.expect(',');
                c.disableResult = result(in.word(), line, where);
            }
            in.expect(')');
            if (!cells_.emplace(num, c).second)
                fail(line, where + "defined twice");
            if (!in.accept(','))
                break;
        }
        if (!in.atEnd())
            fail(line, "unexpected text in BOUNDARY_REGISTER");
    }
    static CellFunction function(const std::string &f, int line, const std::string &where)
    {
        static const std::map<std::string, CellFunction> m{
            {"INPUT", CellFunction::Input},       {"OUTPUT2", CellFunction::Output2},
            {"OUTPUT3", CellFunction::Output3},   {"CONTROL", CellFunction::Control},
            {"CONTROLR", CellFunction::ControlR}, {"INTERNAL", CellFunction::Internal},
            {"CLOCK", CellFunction::Clock},       {"BIDIR", CellFunction::Bidir},
            {"OBSERVE_ONLY", CellFunction::ObserveOnly}};
        const auto it = m.find(f);
        if (it == m.end())
            fail(line, where + "unknown function '" + f + "'");
        return it->second;
    }
    static DisableResult result(const std::string &r, int line, const std::string &where)
    {
        static const std::map<std::string, DisableResult> m{
            {"Z", DisableResult::Z},         {"WEAK0", DisableResult::Weak0}, {"WEAK1", DisableResult::Weak1},
            {"PULL0", DisableResult::Pull0}, {"PULL1", DisableResult::Pull1}, {"KEEPER", DisableResult::Keeper}};
        const auto it = m.find(r);
        if (it == m.end())
            fail(line, where + "unknown disable result '" + r + "'");
        return it->second;
    }

    void validate()
    {
        if (b_.irLength < 2)
            throw BsdlError("INSTRUCTION_LENGTH missing or too small");
        for (const auto &[name, codes] : b_.opcodes)
            for (const auto &c : codes)
                if (c.size() != size_t(b_.irLength))
                    throw BsdlError("opcode of " + name + " does not match INSTRUCTION_LENGTH");
        if (!b_.irCapture.empty() && b_.irCapture.size() != size_t(b_.irLength)) {
            b_.warnings.push_back("INSTRUCTION_CAPTURE does not match INSTRUCTION_LENGTH, ignored");
            b_.irCapture.clear();
        }
        if (b_.boundaryLength != int(cells_.size()))
            throw BsdlError("BOUNDARY_LENGTH is " + std::to_string(b_.boundaryLength) + ", but "
                            + std::to_string(cells_.size()) + " cells are defined");
        for (auto &[num, c] : cells_) {
            if (num >= b_.boundaryLength)
                throw BsdlError("boundary cell " + std::to_string(num) + " is out of range");
            if (c.controlCell && *c.controlCell >= b_.boundaryLength)
                throw BsdlError("boundary cell " + std::to_string(num) + " has no such control cell");
            if (!c.port.empty() && !portIndex_.count(c.port))
                b_.warnings.push_back("boundary cell " + std::to_string(num) + " names unknown port " + c.port);
            b_.cells.push_back(std::move(c));
        }
        if (b_.sampleOpcode().empty())
            b_.warnings.push_back("no SAMPLE opcode, pins cannot be monitored");
    }

    std::vector<Token> t_;
    size_t p_ = 0;
    Bsdl b_;
    std::map<std::string, std::pair<int, int>> ranges_;
    std::map<std::string, size_t> portIndex_;
    std::map<int, Cell> cells_;
};

} // namespace

std::string Bsdl::opcode(const std::string &instruction) const
{
    const auto it = opcodes.find(instruction);
    if (it == opcodes.end() || it->second.empty())
        return {};
    std::string s = it->second.front();
    std::replace(s.begin(), s.end(), 'X', '0');
    return s;
}

std::string Bsdl::sampleOpcode() const
{
    const std::string s = opcode("SAMPLE");
    return s.empty() ? opcode("SAMPLE/PRELOAD") : s;
}

bool Bsdl::matchesIdcode(uint32_t idcode) const
{
    const Bits b = bitsFromU32(idcode);
    return std::any_of(idcodes.begin(), idcodes.end(),
                       [&](const std::string &p) { return matchesPattern(b, p); });
}

bool Bsdl::isForChip(uint32_t idcode) const
{
    const Bits b = bitsFromU32(idcode);
    return idcodes.empty() || std::any_of(idcodes.begin(), idcodes.end(), [&](std::string p) {
        p.replace(0, 4, "XXXX");
        return matchesPattern(b, p);
    });
}

Bsdl parseBsdl(const std::string &text) { return Parser(tokenize(text)).parse(); }

Bsdl loadBsdl(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw BsdlError("cannot open " + path);
    const std::string text((std::istreambuf_iterator<char>(f)), {});
    try {
        return parseBsdl(text);
    } catch (const BsdlError &e) {
        throw BsdlError(path + ": " + e.what());
    }
}

} // namespace properprobe
