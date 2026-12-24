// vm_tiny_c_compiler.cpp
// Tiny-C compiler for Enzo's RP2350/Pico bytecode VM architecture v2.
// Supports int/uint plus 8/16-bit integer types, bool, char, float,
// pointers, arrays/array params, structs/unions,
// native SP/FP call frames, for/while/if, ++/--, bitwise ops, and VM built-ins.
// Build: g++ -std=c++17 -O2 vm_tiny_c_compiler.cpp -o vmcc
// Usage: ./vmcc input.tc -o out.bin --hex out.hex --array out.h

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using std::int32_t;
using std::int64_t;
using std::uint8_t;
using std::uint32_t;
using std::uint64_t;

// ----------------------------- VM opcodes -----------------------------

enum Opcode : uint8_t {
    OP_STORE    = 0x00,
    OP_LOAD     = 0x01,
    OP_MOV      = 0x02,
    OP_MOVI     = 0x03,
    OP_ADD      = 0x04,
    OP_SUB      = 0x05,
    OP_MUL      = 0x06,
    OP_UDIV     = 0x07,
    OP_UCMP     = 0x08,
    OP_JMP      = 0x09,
    OP_JMPZ     = 0x0A,
    OP_JMPNZ    = 0x0B,
    OP_DRWBUFF  = 0x0C,
    OP_PUTPXL   = 0x0D,
    OP_KBRX1    = 0x0E,
    OP_HALT     = 0x0F,
    OP_DRWLN    = 0x10,
    OP_CLRBUFF  = 0x11,
    OP_FILLTRI  = 0x12,
    OP_LOADI    = 0x13,
    OP_STOREI   = 0x14,
    OP_JMPI     = 0x15,
    OP_INC      = 0x16,
    OP_DEC      = 0x17,
    OP_MOVMS    = 0x18,
    OP_GPIOMODE = 0x19,
    OP_GPIOSET  = 0x1A,
    OP_PUSH     = 0x1B,
    OP_POP      = 0x1C,
    OP_CALL     = 0x1D,
    OP_RET      = 0x1E,
    OP_MOVRNDI  = 0x1F,
    OP_SDIV     = 0x20,
    OP_ADDF     = 0x21,
    OP_SUBF     = 0x22,
    OP_MULF     = 0x23,
    OP_DIVF     = 0x24,
    OP_SCMP     = 0x25,
    OP_FCMP     = 0x26,
    OP_SHL      = 0x27,
    OP_USHR     = 0x28,
    OP_SSHR     = 0x29,
    OP_UMOD     = 0x2A,
    OP_SMOD     = 0x2B,
    OP_AND      = 0x2C,
    OP_OR       = 0x2D,
    OP_XOR      = 0x2E,
    OP_NOT      = 0x2F,
    OP_UITOF    = 0x30,
    OP_SITOF    = 0x31,
    OP_FTOUI    = 0x32,
    OP_FTOSI    = 0x33,
    OP_ENTER    = 0x34,
    OP_LEAVE    = 0x35,
    OP_SINF     = 0x36,
    OP_COSF     = 0x37,
    OP_FILLTRI_GOURAUD = 0x38,
    OP_FILLTRI3D_Z = 0x39,
    OP_FILLQUAD3D_Z = 0x3A,
    OP_MOV_RENDER_STAT = 0x3B,
    OP_SET_RENDER_STATS = 0x3C,
    OP_FILLQUAD3D_GOURAUD_Z = 0x3D,
    OP_FILLTRI3D_GOURAUD_Z = 0x3E,
    OP_FILLTRI3D_TEX_Z = 0x3F,
    OP_FILLQUAD3D_TEX_Z = 0x40,
    OP_FILLQUAD3D_TEX_Z_TILED = 0x41,
    OP_FILE_EXIST = 0x42,
    OP_FILE_DEL = 0x43,
    OP_FILE_MAKE = 0x44,
    OP_FILE_SIZE = 0x45,
    OP_FILE_RD = 0x46,
    OP_FILE_WR = 0x47,
    OP_DIR_MAKE = 0x48,
    OP_DIR_DEL = 0x49,
    OP_DIR_ENTRY = 0x4A,
    OP_FILLRECT2D = 0x4B,
    OP_FILLRECT2D_TEX = 0x4C,
    OP_FILLRECT2D_TEX_MASKING = 0x4D,
    OP_PUTFONT = 0x4E,
    OP_VGA4_PRESENT = 0x4F,
    OP_VGA4_CLEAR = 0x50,
    OP_VGA4_PUTPXL = 0x51,
    OP_VGA4_FILLRECT = 0x52,
    OP_VGA4_DRWLN = 0x53,
    OP_VGA4_PUTGLYPH = 0x54,
    OP_RUNPROG = 0x55,
    OP_FILL_PACKED_TERRAIN_MESH_LIST = 0x56,
    OP_SDMOUNT = 0x57,
    OP_FILLTRI3D_TEX_Z_MASK = 0x58,
    OP_FILLQUAD3D_TEX_Z_MASK = 0x59,
};

enum CmpOp : uint8_t {
    CMP_LT = 0,
    CMP_GT = 1,
    CMP_EQ = 2,
    CMP_NE = 3,
    CMP_GE = 4,
    CMP_LE = 5,
};

static constexpr int REG_RET       = 0;
static constexpr int REG_RET_HI    = 1;
static constexpr int REG_TMP_FIRST = 2;
static constexpr int REG_TMP_LAST  = 29;
static constexpr int REG_ADDR      = 30;
static constexpr int REG_SCRATCH   = 31;
static constexpr int REG_EQ_FLAG   = 32;
static constexpr int REG_GT_FLAG   = 33;
static constexpr int REG_GE_FLAG   = 34;
static constexpr int REG_SP        = 35;
static constexpr int REG_FP        = 36;

// ----------------------------- errors/types -----------------------------

struct CompileError : public std::runtime_error {
    explicit CompileError(const std::string& msg) : std::runtime_error(msg) {}
};

enum class TypeKind { Void, Int, UInt, Float, Double, Pointer, Array, Function, Struct, Union };

enum class NumKind { Int, UInt, Float, Double };

struct CType {
    TypeKind kind = TypeKind::Int;
    uint8_t bits = 32;
    bool isBool = false;
    bool isChar = false;
    bool isConst = false;
    bool isVolatile = false;
    std::string tag;
    std::shared_ptr<CType> pointee;
    uint32_t arrayLength = 0;
    std::vector<CType> paramTypes;
    bool isVariadic = false;
};

static CType makeType(TypeKind k) {
    CType t;
    t.kind = k;
    if (k == TypeKind::Double) {
        t.bits = 64;
    } else if (k == TypeKind::Void || k == TypeKind::Float || k == TypeKind::Pointer ||
        k == TypeKind::Struct || k == TypeKind::Union) {
        t.bits = 32;
    }
    return t;
}

static CType makeIntType(uint8_t bits, bool isUnsigned = false) {
    CType t;
    t.kind = isUnsigned ? TypeKind::UInt : TypeKind::Int;
    t.bits = bits;
    return t;
}

static CType makeBoolType() {
    CType t = makeIntType(8, true);
    t.isBool = true;
    return t;
}

static CType makeCharType() {
    CType t = makeIntType(8, true);
    t.isChar = true;
    return t;
}

static CType makeAggregateType(TypeKind k, const std::string& tag) {
    CType t;
    t.kind = k;
    t.bits = 32;
    t.tag = tag;
    return t;
}

static CType makePointer(const CType& base) {
    CType t;
    t.kind = TypeKind::Pointer;
    t.bits = 32;
    t.pointee = std::make_shared<CType>(base);
    return t;
}

static CType makeArray(const CType& element, uint32_t length) {
    CType t;
    t.kind = TypeKind::Array;
    t.bits = 32;
    t.pointee = std::make_shared<CType>(element);
    t.arrayLength = length;
    return t;
}

static CType makeFunctionType(const CType& result, const std::vector<CType>& params,
                              bool variadic = false) {
    CType t;
    t.kind = TypeKind::Function;
    t.bits = 32;
    t.pointee = std::make_shared<CType>(result);
    t.paramTypes = params;
    t.isVariadic = variadic;
    return t;
}

static bool sameType(const CType& a, const CType& b) {
    if (a.kind != b.kind) return false;
    if ((a.kind == TypeKind::Int || a.kind == TypeKind::UInt) &&
        (a.bits != b.bits || a.isBool != b.isBool || a.isChar != b.isChar)) return false;
    if (a.kind == TypeKind::Pointer) {
        if (!a.pointee || !b.pointee) return false;
        return sameType(*a.pointee, *b.pointee);
    }
    if (a.kind == TypeKind::Array) {
        return a.arrayLength == b.arrayLength && a.pointee && b.pointee &&
               sameType(*a.pointee, *b.pointee);
    }
    if (a.kind == TypeKind::Function) {
        if (!a.pointee || !b.pointee || !sameType(*a.pointee, *b.pointee) ||
            a.isVariadic != b.isVariadic || a.paramTypes.size() != b.paramTypes.size()) return false;
        for (size_t i = 0; i < a.paramTypes.size(); ++i) {
            if (!sameType(a.paramTypes[i], b.paramTypes[i])) return false;
        }
        return true;
    }
    if (a.kind == TypeKind::Struct || a.kind == TypeKind::Union) return a.tag == b.tag;
    return true;
}

static std::string typeName(const CType& t) {
    switch (t.kind) {
        case TypeKind::Void: return "void";
        case TypeKind::Int:
            if (t.bits == 8) return "int8";
            if (t.bits == 16) return "int16";
            if (t.bits == 64) return "long";
            return "int";
        case TypeKind::UInt:
            if (t.isBool) return "bool";
            if (t.isChar) return "char";
            if (t.bits == 8) return "uint8";
            if (t.bits == 16) return "uint16";
            if (t.bits == 64) return "unsigned long";
            return "uint";
        case TypeKind::Float: return "float";
        case TypeKind::Double: return "double";
        case TypeKind::Pointer:
            return std::string(t.pointee ? typeName(*t.pointee) : "<?>") + "*";
        case TypeKind::Array:
            return std::string(t.pointee ? typeName(*t.pointee) : "<?>") +
                   "[" + std::to_string(t.arrayLength) + "]";
        case TypeKind::Function: {
            std::string out = std::string(t.pointee ? typeName(*t.pointee) : "<?>") + "(";
            for (size_t i = 0; i < t.paramTypes.size(); ++i) {
                if (i) out += ", ";
                out += typeName(t.paramTypes[i]);
            }
            if (t.isVariadic) out += t.paramTypes.empty() ? "..." : ", ...";
            return out + ")";
        }
        case TypeKind::Struct:
            return "struct " + t.tag;
        case TypeKind::Union:
            return "union " + t.tag;
    }
    return "<?>";
}

static bool isInteger(const CType& t) { return t.kind == TypeKind::Int || t.kind == TypeKind::UInt; }
static bool isNumeric(const CType& t) { return t.kind == TypeKind::Int || t.kind == TypeKind::UInt || t.kind == TypeKind::Float || t.kind == TypeKind::Double; }
static bool isPointer(const CType& t) { return t.kind == TypeKind::Pointer; }
static bool isArrayType(const CType& t) { return t.kind == TypeKind::Array; }
static bool isFunctionType(const CType& t) { return t.kind == TypeKind::Function; }
static bool isFunctionPointerType(const CType& t) {
    return isPointer(t) && t.pointee && isFunctionType(*t.pointee);
}
static bool isAggregate(const CType& t) { return t.kind == TypeKind::Struct || t.kind == TypeKind::Union; }
static bool isVoidType(const CType& t) { return t.kind == TypeKind::Void; }
static bool isSubWordInteger(const CType& t) { return isInteger(t) && t.bits < 32; }
static bool isWideInteger(const CType& t) { return isInteger(t) && t.bits == 64; }
static bool isDoubleType(const CType& t) { return t.kind == TypeKind::Double; }
static bool isWideScalar(const CType& t) { return isWideInteger(t) || isDoubleType(t); }

static bool containsVolatileQualification(const CType& t) {
    if (t.isVolatile) return true;
    if (t.pointee && containsVolatileQualification(*t.pointee)) return true;
    for (const CType& param : t.paramTypes) {
        if (containsVolatileQualification(param)) return true;
    }
    return false;
}

static CType promotedIntegerType(const CType& t) {
    // Every 8/16-bit value (including unsigned values) fits in this target's int.
    if (isInteger(t) && t.bits < 32) return makeType(TypeKind::Int);
    return t;
}

static CType commonArithmeticType(const CType& a, const CType& b) {
    if (isVoidType(a) || isVoidType(b)) throw CompileError("void value used in expression");
    if (a.kind == TypeKind::Double || b.kind == TypeKind::Double) return makeType(TypeKind::Double);
    if (a.kind == TypeKind::Float || b.kind == TypeKind::Float) return makeType(TypeKind::Float);
    if (!isInteger(a) || !isInteger(b)) {
        if (a.kind == TypeKind::UInt || b.kind == TypeKind::UInt) return makeType(TypeKind::UInt);
        return makeType(TypeKind::Int);
    }
    CType pa = promotedIntegerType(a);
    CType pb = promotedIntegerType(b);
    uint8_t aBits = pa.bits;
    uint8_t bBits = pb.bits;
    uint8_t bits = std::max(aBits, bBits);
    bool aUnsigned = pa.kind == TypeKind::UInt;
    bool bUnsigned = pb.kind == TypeKind::UInt;
    bool resultUnsigned = false;
    if (aUnsigned == bUnsigned) resultUnsigned = aUnsigned;
    else if (aUnsigned && aBits >= bBits) resultUnsigned = true;
    else if (bUnsigned && bBits >= aBits) resultUnsigned = true;
    else resultUnsigned = false;
    return bits == 64 ? makeIntType(64, resultUnsigned) : makeType(resultUnsigned ? TypeKind::UInt : TypeKind::Int);
}

static uint32_t floatBits(float f) {
    uint32_t u = 0;
    static_assert(sizeof(float) == sizeof(uint32_t), "float must be 32-bit");
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

static float bitsToFloat(uint32_t u) {
    float f = 0.0f;
    static_assert(sizeof(float) == sizeof(uint32_t), "float must be 32-bit");
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

static uint64_t doubleBits(double d) {
    uint64_t u = 0;
    static_assert(sizeof(double) == sizeof(uint64_t), "double must be 64-bit");
    std::memcpy(&u, &d, sizeof(u));
    return u;
}

static double bitsToDouble(uint64_t u) {
    double d = 0.0;
    static_assert(sizeof(double) == sizeof(uint64_t), "double must be 64-bit");
    std::memcpy(&d, &u, sizeof(d));
    return d;
}

static std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw CompileError("could not open input file: " + path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}


// ----------------------------- preprocessor -----------------------------
// Tiny-C's preprocessor intentionally stays source-level and deterministic.

struct PpMacro {
    bool functionLike = false;
    std::vector<std::string> params;
    std::string replacement;
};

using PpMacroMap = std::unordered_map<std::string, PpMacro>;

static bool ppIsIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

static bool ppIsIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

static std::string ppTrimLeft(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) i++;
    return s.substr(i);
}

static std::string ppTrimRight(const std::string& s) {
    size_t n = s.size();
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) n--;
    return s.substr(0, n);
}

static std::string ppLocation(const std::string& file, int line, int col = 1) {
    std::ostringstream ss;
    if (!file.empty()) ss << file << ":";
    ss << line << ":" << col << ": ";
    return ss.str();
}

static std::string ppNormalizePath(const std::string& path) {
    namespace fs = std::filesystem;
    try {
        fs::path p(path);
        if (p.is_relative()) p = fs::absolute(p);
        p = p.lexically_normal();
        return p.string();
    } catch (const std::exception&) {
        return path;
    }
}

static std::string ppParentPath(const std::string& path) {
    namespace fs = std::filesystem;
    fs::path p(path);
    fs::path parent = p.parent_path();
    if (parent.empty()) parent = fs::current_path();
    return parent.string();
}

static std::string ppLineFileEscape(const std::string& file) {
    std::string out;
    for (char c : file) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

static void ppAddDefine(PpMacroMap& defs,
                        const std::string& text,
                        const std::string& file,
                        int lineForError) {
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
    if (i >= text.size() || !ppIsIdentStart(text[i])) {
        std::ostringstream ss;
        ss << ppLocation(file, lineForError) << "expected identifier after #define";
        throw CompileError(ss.str());
    }
    std::string name;
    while (i < text.size() && ppIsIdentChar(text[i])) name.push_back(text[i++]);
    PpMacro macro;
    if (i < text.size() && text[i] == '(') {
        macro.functionLike = true;
        i++;
        while (true) {
            while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
            if (i < text.size() && text[i] == ')') { i++; break; }
            if (i >= text.size() || !ppIsIdentStart(text[i])) {
                throw CompileError(ppLocation(file, lineForError) + "expected parameter name in function-like macro");
            }
            std::string param;
            while (i < text.size() && ppIsIdentChar(text[i])) param.push_back(text[i++]);
            if (std::find(macro.params.begin(), macro.params.end(), param) != macro.params.end()) {
                throw CompileError(ppLocation(file, lineForError) + "duplicate macro parameter: " + param);
            }
            macro.params.push_back(param);
            while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
            if (i < text.size() && text[i] == ',') { i++; continue; }
            if (i < text.size() && text[i] == ')') { i++; break; }
            throw CompileError(ppLocation(file, lineForError) + "expected ',' or ')' in macro parameter list");
        }
    }
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
    macro.replacement = ppTrimRight(text.substr(i));
    defs[name] = std::move(macro);
}

// Comments are replaced before directives or macro expansion, with state
// carried across physical lines. Keep spaces/newlines for useful locations.
static std::string ppStripComments(std::string line, bool& inComment) {
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        if (inComment) {
            if (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '/') {
                line[i] = line[i + 1] = ' ';
                ++i;
                inComment = false;
            } else line[i] = ' ';
        } else if (quote) {
            if (line[i] == '\\' && i + 1 < line.size()) ++i;
            else if (line[i] == quote) quote = 0;
        } else if (line[i] == '"' || line[i] == '\'') {
            quote = line[i];
        } else if (line[i] == '/' && i + 1 < line.size()) {
            if (line[i + 1] == '/') {
                std::fill(line.begin() + i, line.end(), ' ');
                break;
            }
            if (line[i + 1] == '*') {
                line[i] = line[i + 1] = ' ';
                ++i;
                inComment = true;
            }
        }
    }
    return line;
}

static bool ppParseMacroInvocation(const std::string& text,
                                   size_t& pos,
                                   std::vector<std::string>& args) {
    size_t i = pos;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i >= text.size() || text[i] != '(') return false;
    ++i;
    size_t argStart = i;
    int parenDepth = 1;
    char quote = 0;
    bool escaped = false;
    while (i < text.size()) {
        char c = text[i];
        if (quote) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == quote) quote = 0;
            ++i;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            ++i;
            continue;
        }
        if (c == '(') {
            ++parenDepth;
            ++i;
            continue;
        }
        if (c == ')') {
            --parenDepth;
            if (parenDepth == 0) {
                std::string finalArg = ppTrimLeft(ppTrimRight(text.substr(argStart, i - argStart)));
                if (!args.empty() || !finalArg.empty()) args.push_back(std::move(finalArg));
                pos = i + 1;
                return true;
            }
            ++i;
            continue;
        }
        if (c == ',' && parenDepth == 1) {
            args.push_back(ppTrimLeft(ppTrimRight(text.substr(argStart, i - argStart))));
            argStart = ++i;
            continue;
        }
        ++i;
    }
    throw CompileError("unterminated function-like macro invocation");
}

static std::string ppSubstituteMacroParams(const std::string& replacement,
                                           const std::vector<std::string>& params,
                                           const std::vector<std::string>& args) {
    std::unordered_map<std::string, size_t> paramIndexes;
    for (size_t i = 0; i < params.size(); ++i) paramIndexes[params[i]] = i;

    std::string out;
    size_t i = 0;
    while (i < replacement.size()) {
        char c = replacement[i];
        if (c == '"' || c == '\'') {
            char quote = c;
            out.push_back(replacement[i++]);
            while (i < replacement.size()) {
                char d = replacement[i++];
                out.push_back(d);
                if (d == '\\' && i < replacement.size()) out.push_back(replacement[i++]);
                else if (d == quote) break;
            }
            continue;
        }
        if (ppIsIdentStart(c)) {
            size_t start = i++;
            while (i < replacement.size() && ppIsIdentChar(replacement[i])) ++i;
            std::string name = replacement.substr(start, i - start);
            auto param = paramIndexes.find(name);
            if (param != paramIndexes.end()) out += args[param->second];
            else out += name;
            continue;
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

static std::string ppExpandMacrosText(const std::string& text,
                                      const PpMacroMap& defs,
                                      std::unordered_set<std::string>& disabled,
                                      int depth = 0) {
    if (depth > 64) throw CompileError("preprocessor macro expansion is too deep");
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        char c = text[i];

        if (c == '"') {
            out.push_back(c); i++;
            while (i < text.size()) {
                char d = text[i];
                out.push_back(d); i++;
                if (d == '\\' && i < text.size()) { out.push_back(text[i]); i++; continue; }
                if (d == '"') break;
            }
            continue;
        }

        if (c == '\'') {
            out.push_back(c); i++;
            while (i < text.size()) {
                char d = text[i];
                out.push_back(d); i++;
                if (d == '\\' && i < text.size()) { out.push_back(text[i]); i++; continue; }
                if (d == '\'') break;
            }
            continue;
        }

        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            out.append(text, i, std::string::npos);
            break;
        }

        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            out.push_back(text[i++]); out.push_back(text[i++]);
            while (i < text.size()) {
                if (i + 1 < text.size() && text[i] == '*' && text[i + 1] == '/') {
                    out.push_back(text[i++]); out.push_back(text[i++]);
                    break;
                }
                out.push_back(text[i++]);
            }
            continue;
        }

        // A preprocessing number is one token: its suffix/exponent must not
        // be mistaken for a macro name (e.g. 1ULL with a macro named ULL).
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1])))) {
            size_t start = i++;
            while (i < text.size()) {
                char d = text[i];
                if (ppIsIdentChar(d) || d == '.') ++i;
                else if ((d == '+' || d == '-') &&
                         (text[i - 1] == 'e' || text[i - 1] == 'E' || text[i - 1] == 'p' || text[i - 1] == 'P')) ++i;
                else break;
            }
            out.append(text, start, i - start);
            continue;
        }

        if (ppIsIdentStart(c)) {
            std::string name;
            size_t start = i;
            while (i < text.size() && ppIsIdentChar(text[i])) name.push_back(text[i++]);
            auto it = defs.find(name);
            if (it != defs.end() && !disabled.count(name)) {
                const PpMacro& macro = it->second;
                std::string replacement;
                if (macro.functionLike) {
                    size_t invocationEnd = i;
                    std::vector<std::string> args;
                    if (!ppParseMacroInvocation(text, invocationEnd, args)) {
                        out.append(text, start, i - start);
                        continue;
                    }
                    if (args.empty() && macro.params.size() == 1) args.emplace_back();
                    if (args.size() != macro.params.size()) {
                        std::ostringstream ss;
                        ss << "macro '" << name << "' expects " << macro.params.size()
                           << " argument" << (macro.params.size() == 1 ? "" : "s")
                           << " but received " << args.size();
                        throw CompileError(ss.str());
                    }
                    for (std::string& arg : args) {
                        arg = ppExpandMacrosText(arg, defs, disabled, depth + 1);
                    }
                    replacement = ppSubstituteMacroParams(macro.replacement, macro.params, args);
                    i = invocationEnd;
                } else {
                    replacement = macro.replacement;
                }
                disabled.insert(name);
                out += " " + ppExpandMacrosText(replacement, defs, disabled, depth + 1) + " ";
                disabled.erase(name);
            } else {
                out.append(text, start, i - start);
            }
            continue;
        }

        out.push_back(c);
        i++;
    }
    return out;
}

static std::string ppExpandMacrosText(const std::string& text,
                                      const PpMacroMap& defs) {
    std::unordered_set<std::string> disabled;
    return ppExpandMacrosText(text, defs, disabled);
}

static std::string ppExpandMacrosTextAt(const std::string& text,
                                        const PpMacroMap& defs,
                                        const std::string& file,
                                        int line) {
    try {
        return ppExpandMacrosText(text, defs);
    } catch (const CompileError& e) {
        throw CompileError(ppLocation(file, line) + e.what());
    }
}

class PpConditionParser {
public:
    PpConditionParser(std::string text,
                      const PpMacroMap& defs,
                      const std::string& file,
                      int line)
        : defs_(defs), file_(file), line_(line) {
        // Evaluate defined operands before macro expansion; unlike ordinary
        // identifiers these must not have their replacement lists substituted.
        std::string prepared;
        size_t i = 0;
        while (i < text.size()) {
            if (!ppIsIdentStart(text[i])) { prepared.push_back(text[i++]); continue; }
            size_t start = i++;
            while (i < text.size() && ppIsIdentChar(text[i])) ++i;
            if (text.substr(start, i - start) != "defined") {
                prepared.append(text, start, i - start);
                continue;
            }
            auto skip = [&]() { while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i; };
            skip();
            bool parens = i < text.size() && text[i] == '(';
            if (parens) { ++i; skip(); }
            if (i == text.size() || !ppIsIdentStart(text[i]))
                throw CompileError(ppLocation(file_, line_) + "expected identifier after defined");
            start = i++;
            while (i < text.size() && ppIsIdentChar(text[i])) ++i;
            std::string name = text.substr(start, i - start);
            if (parens) {
                skip();
                if (i == text.size() || text[i++] != ')')
                    throw CompileError(ppLocation(file_, line_) + "expected ')' after defined operand");
            }
            prepared += defs_.count(name) ? " 1 " : " 0 ";
        }
        text_ = ppExpandMacrosText(prepared, defs_);
    }

    int64_t parse() {
        int64_t v = parseConditional();
        skipWs();
        if (pos_ != text_.size()) {
            throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) + "unexpected token in #if expression");
        }
        return v;
    }

private:
    std::string text_;
    const PpMacroMap& defs_;
    std::string file_;
    int line_ = 1;
    size_t pos_ = 0;

    int64_t parseConditional() {
        int64_t condition = parseLogicalOr();
        if (!match("?")) return condition;
        int64_t whenTrue = parseConditional();
        if (!match(":")) {
            throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) +
                               "expected ':' in #if conditional expression");
        }
        int64_t whenFalse = parseConditional();
        return condition ? whenTrue : whenFalse;
    }

    char peek(size_t off = 0) const {
        size_t p = pos_ + off;
        return p < text_.size() ? text_[p] : '\0';
    }

    void skipWs() {
        while (std::isspace(static_cast<unsigned char>(peek()))) pos_++;
    }

    bool match(const std::string& s) {
        skipWs();
        if (text_.compare(pos_, s.size(), s) == 0) {
            pos_ += s.size();
            return true;
        }
        return false;
    }

    std::string parseIdent() {
        skipWs();
        if (!ppIsIdentStart(peek())) return "";
        std::string out;
        while (ppIsIdentChar(peek())) out.push_back(text_[pos_++]);
        return out;
    }

    int64_t parseLogicalOr() {
        int64_t v = parseLogicalAnd();
        while (match("||")) v = (parseLogicalAnd() || v) ? 1 : 0;
        return v;
    }

    int64_t parseLogicalAnd() {
        int64_t v = parseBitwiseOr();
        while (match("&&")) v = (parseBitwiseOr() && v) ? 1 : 0;
        return v;
    }

    int64_t parseBitwiseOr() {
        int64_t v = parseBitwiseXor();
        for (;;) {
            skipWs();
            if (peek() == '|' && peek(1) != '|') {
                pos_++;
                v = v | parseBitwiseXor();
            } else return v;
        }
    }

    int64_t parseBitwiseXor() {
        int64_t v = parseBitwiseAnd();
        while (match("^")) v = v ^ parseBitwiseAnd();
        return v;
    }

    int64_t parseBitwiseAnd() {
        int64_t v = parseEquality();
        for (;;) {
            skipWs();
            if (peek() == '&' && peek(1) != '&') {
                pos_++;
                v = v & parseEquality();
            } else return v;
        }
    }

    int64_t parseEquality() {
        int64_t v = parseRelational();
        for (;;) {
            if (match("==")) v = (v == parseRelational()) ? 1 : 0;
            else if (match("!=")) v = (v != parseRelational()) ? 1 : 0;
            else return v;
        }
    }

    int64_t parseRelational() {
        int64_t v = parseShift();
        for (;;) {
            if (match("<=")) v = (v <= parseShift()) ? 1 : 0;
            else if (match(">=")) v = (v >= parseShift()) ? 1 : 0;
            else if (match("<")) v = (v < parseShift()) ? 1 : 0;
            else if (match(">")) v = (v > parseShift()) ? 1 : 0;
            else return v;
        }
    }

    int64_t parseShift() {
        int64_t v = parseAdd();
        for (;;) {
            if (match("<<")) v = v << (parseAdd() & 63);
            else if (match(">>")) v = v >> (parseAdd() & 63);
            else return v;
        }
    }

    int64_t parseAdd() {
        int64_t v = parseMul();
        for (;;) {
            if (match("+")) v += parseMul();
            else if (match("-")) v -= parseMul();
            else return v;
        }
    }

    int64_t parseMul() {
        int64_t v = parseUnary();
        for (;;) {
            if (match("*")) v *= parseUnary();
            else if (match("/")) {
                int64_t rhs = parseUnary();
                v = rhs == 0 ? 0 : v / rhs;
            } else if (match("%")) {
                int64_t rhs = parseUnary();
                v = rhs == 0 ? 0 : v % rhs;
            } else return v;
        }
    }

    int64_t parseUnary() {
        skipWs();
        if (match("!")) return parseUnary() ? 0 : 1;
        if (match("~")) return ~parseUnary();
        if (match("+")) return parseUnary();
        if (match("-")) return -parseUnary();
        return parsePrimary();
    }

    int64_t parsePrimary() {
        skipWs();
        if (match("(")) {
            int64_t v = parseConditional();
            if (!match(")")) {
                throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) + "expected ')' in #if expression");
            }
            return v;
        }

        if (text_.compare(pos_, 7, "defined") == 0 &&
            (pos_ + 7 >= text_.size() || !ppIsIdentChar(text_[pos_ + 7]))) {
            pos_ += 7;
            skipWs();
            std::string name;
            if (match("(")) {
                name = parseIdent();
                if (name.empty() || !match(")")) {
                    throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) + "bad defined() expression");
                }
            } else {
                name = parseIdent();
                if (name.empty()) {
                    throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) + "expected identifier after defined");
                }
            }
            return defs_.count(name) ? 1 : 0;
        }

        if (std::isdigit(static_cast<unsigned char>(peek()))) {
            size_t start = pos_;
            int base = 10;
            if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
                pos_ += 2;
                base = 16;
                while (std::isxdigit(static_cast<unsigned char>(peek()))) pos_++;
            } else {
                if (peek() == '0') base = 8;
                while (std::isdigit(static_cast<unsigned char>(peek()))) pos_++;
            }
            while (peek() == 'u' || peek() == 'U' || peek() == 'l' || peek() == 'L') pos_++;
            std::string s = text_.substr(start, pos_ - start);
            size_t suffix = s.find_first_of("uUlL");
            if (suffix != std::string::npos) s = s.substr(0, suffix);
            if (base == 16 && s.size() <= 2) return 0;
            size_t used = 0;
            int64_t value = std::stoll(s, &used, base);
            if (used != s.size()) throw CompileError(ppLocation(file_, line_) + "invalid integer in #if expression");
            return value;
        }

        std::string name = parseIdent();
        if (!name.empty()) {
            // All macros have already been expanded as tokens, not evaluated
            // independently (which would implicitly parenthesize each macro).
            return 0;
        }

        throw CompileError(ppLocation(file_, line_, static_cast<int>(pos_ + 1)) + "expected value in #if expression");
    }
};

struct PreprocessContext {
    PpMacroMap defs;
    std::vector<std::string> includePaths;
    std::unordered_set<std::string> onceFiles;
    std::vector<std::string> includeStack;
};

struct IncludeTarget {
    std::string path;
    bool angled = false;
};

static bool ppDirectiveNameMatches(const std::string& text, const char* name) {
    size_t n = std::strlen(name);
    return text.compare(0, n, name) == 0 &&
           (text.size() == n || std::isspace(static_cast<unsigned char>(text[n])));
}

static IncludeTarget ppParseIncludeTarget(std::string rest,
                                          const PpMacroMap& defs,
                                          const std::string& file,
                                          int line) {
    rest = ppTrimLeft(ppTrimRight(rest));
    if (rest.empty()) throw CompileError(ppLocation(file, line) + "expected include path");
    if (rest[0] != '"' && rest[0] != '<') {
        rest = ppTrimLeft(ppTrimRight(ppExpandMacrosText(rest, defs)));
    }
    IncludeTarget target;
    if (!rest.empty() && rest[0] == '"') {
        size_t end = rest.find('"', 1);
        if (end == std::string::npos) throw CompileError(ppLocation(file, line) + "unterminated quoted include path");
        target.path = rest.substr(1, end - 1);
        target.angled = false;
        return target;
    }
    if (!rest.empty() && rest[0] == '<') {
        size_t end = rest.find('>', 1);
        if (end == std::string::npos) throw CompileError(ppLocation(file, line) + "unterminated angle include path");
        target.path = rest.substr(1, end - 1);
        target.angled = true;
        return target;
    }
    throw CompileError(ppLocation(file, line) + "expected #include \"file\" or #include <file>");
}

static std::string ppResolveInclude(const IncludeTarget& target,
                                    const std::string& includingFile,
                                    const PreprocessContext& ctx,
                                    int line) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    fs::path includePath(target.path);
    if (includePath.is_absolute()) candidates.push_back(includePath);
    else {
        if (!target.angled) candidates.push_back(fs::path(ppParentPath(includingFile)) / includePath);
        for (const std::string& dir : ctx.includePaths) candidates.push_back(fs::path(dir) / includePath);
    }
    for (const fs::path& c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec) && fs::is_regular_file(c, ec)) return ppNormalizePath(c.string());
    }
    std::ostringstream ss;
    ss << ppLocation(includingFile, line) << "could not find include '" << target.path << "'";
    if (!ctx.includePaths.empty()) {
        ss << " in include paths";
    }
    throw CompileError(ss.str());
}

static std::string preprocessFileRecursive(const std::string& file, PreprocessContext& ctx) {
    std::string normalized = ppNormalizePath(file);
    if (ctx.onceFiles.count(normalized)) return "";
    // Guarded include cycles are valid. Unguarded recursion is bounded instead
    // of rejecting a file before its include guard can be evaluated.
    if (ctx.includeStack.size() >= 128) throw CompileError("#include nesting is too deep: " + normalized);
    ctx.includeStack.push_back(normalized);

    std::string source = readFile(normalized);
    std::ostringstream out;
    out << "#line 1 \"" << ppLineFileEscape(normalized) << "\"\n";

    // tuple fields: parentActive, active, branchTaken/elseSeen packed below.
    struct CondFrame {
        bool parentActive = true;
        bool active = true;
        bool branchTaken = false;
        bool elseSeen = false;
    };
    std::vector<CondFrame> conds;

    auto currentActive = [&]() {
        for (const CondFrame& f : conds) if (!f.active) return false;
        return true;
    };

    size_t pos = 0;
    int lineNo = 1;
    bool inComment = false;
    while (pos < source.size()) {
        size_t lineEnd;
        bool hasNl;
        int consumedLines = 0;
        std::string line;
        for (;;) {
            lineEnd = source.find('\n', pos);
            hasNl = lineEnd != std::string::npos;
            if (!hasNl) lineEnd = source.size();
            std::string part = source.substr(pos, lineEnd - pos);
            if (!part.empty() && part.back() == '\r') part.pop_back();
            ++consumedLines;
            bool splice = hasNl && !part.empty() && part.back() == '\\';
            if (splice) part.pop_back();
            line += part;
            if (!splice) break;
            pos = lineEnd + 1;
        }
        line = ppStripComments(std::move(line), inComment);
        std::string trimmed = ppTrimLeft(line);
        bool active = currentActive();
        bool emittedLineMarker = false;

        if (!trimmed.empty() && trimmed[0] == '#') {
            std::string directive = ppTrimLeft(trimmed.substr(1));
            if (ppDirectiveNameMatches(directive, "embed")) {
                // #embed "file": the file's bytes, as array initializer
                // elements. The parser reads the file itself, so large
                // files never become text.
                if (active) {
                    IncludeTarget target = ppParseIncludeTarget(directive.substr(5), ctx.defs, normalized, lineNo);
                    std::string resolved = ppResolveInclude(target, normalized, ctx, lineNo);
                    out << "__narm_embed(\"" << ppLineFileEscape(resolved) << "\")";
                }
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "include")) {
                if (active) {
                    IncludeTarget target = ppParseIncludeTarget(directive.substr(7), ctx.defs, normalized, lineNo);
                    std::string resolved = ppResolveInclude(target, normalized, ctx, lineNo);
                    out << preprocessFileRecursive(resolved, ctx);
                    out << "#line " << (lineNo + consumedLines) << " \"" << ppLineFileEscape(normalized) << "\"\n";
                    emittedLineMarker = true;
                } else {
                    out << '\n';
                }
            } else if (ppDirectiveNameMatches(directive, "define")) {
                if (active) ppAddDefine(ctx.defs, directive.substr(6), normalized, lineNo);
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "undef")) {
                if (active) {
                    std::string name = ppTrimLeft(ppTrimRight(directive.substr(5)));
                    if (name.empty() || !ppIsIdentStart(name[0])) {
                        throw CompileError(ppLocation(normalized, lineNo) + "expected identifier after #undef");
                    }
                    ctx.defs.erase(name);
                }
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "ifdef") ||
                       ppDirectiveNameMatches(directive, "ifndef") ||
                       ppDirectiveNameMatches(directive, "if")) {
                bool parent = currentActive();
                bool cond = false;
                if (ppDirectiveNameMatches(directive, "ifdef")) {
                    std::string name = ppTrimLeft(ppTrimRight(directive.substr(5)));
                    cond = ctx.defs.count(name) != 0;
                } else if (ppDirectiveNameMatches(directive, "ifndef")) {
                    std::string name = ppTrimLeft(ppTrimRight(directive.substr(6)));
                    cond = ctx.defs.count(name) == 0;
                } else if (parent) {
                    PpConditionParser parser(directive.substr(2), ctx.defs, normalized, lineNo);
                    cond = parser.parse() != 0;
                }
                conds.push_back(CondFrame{parent, parent && cond, parent && cond, false});
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "elif")) {
                if (conds.empty()) throw CompileError(ppLocation(normalized, lineNo) + "#elif without #if");
                CondFrame& f = conds.back();
                if (f.elseSeen) throw CompileError(ppLocation(normalized, lineNo) + "#elif after #else");
                if (!f.parentActive || f.branchTaken) {
                    f.active = false;
                } else {
                    PpConditionParser parser(directive.substr(4), ctx.defs, normalized, lineNo);
                    bool cond = parser.parse() != 0;
                    f.active = cond;
                    f.branchTaken = cond;
                }
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "else")) {
                if (conds.empty()) throw CompileError(ppLocation(normalized, lineNo) + "#else without #if");
                CondFrame& f = conds.back();
                if (f.elseSeen) throw CompileError(ppLocation(normalized, lineNo) + "duplicate #else");
                f.active = f.parentActive && !f.branchTaken;
                f.branchTaken = true;
                f.elseSeen = true;
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "endif")) {
                if (conds.empty()) throw CompileError(ppLocation(normalized, lineNo) + "#endif without #if");
                conds.pop_back();
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "pragma")) {
                std::string value = ppTrimLeft(ppTrimRight(directive.substr(6)));
                if (active && value == "once") ctx.onceFiles.insert(normalized);
                else if (active) throw CompileError(ppLocation(normalized, lineNo) + "unsupported pragma: " + value);
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "error")) {
                if (active) throw CompileError(ppLocation(normalized, lineNo) + ppTrimLeft(directive.substr(5)));
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "warning")) {
                if (active) std::cerr << "vmcc warning: " << ppLocation(normalized, lineNo) << ppTrimLeft(directive.substr(7)) << "\n";
                out << '\n';
            } else if (ppDirectiveNameMatches(directive, "line")) {
                if (active) out << "#" << directive << "\n";
                else out << '\n';
                emittedLineMarker = active;
            } else {
                if (active) throw CompileError(ppLocation(normalized, lineNo) + "unsupported preprocessor directive '#" + directive + "'");
                out << '\n';
            }
        } else if (active) {
            out << ppExpandMacrosTextAt(line, ctx.defs, normalized, lineNo);
            if (hasNl) out << '\n';
        } else {
            if (hasNl) out << '\n';
        }

        if (!emittedLineMarker) for (int n = 1; n < consumedLines; ++n) out << '\n';
        if (!hasNl) break;
        pos = lineEnd + 1;
        lineNo += consumedLines;
    }

    if (inComment) throw CompileError(ppLocation(normalized, lineNo) + "unterminated block comment");
    if (!conds.empty()) throw CompileError(ppLocation(normalized, lineNo) + "unterminated #if/#ifdef block");
    ctx.includeStack.pop_back();
    return out.str();
}

static std::string preprocessSourceFile(const std::string& inputPath,
                                        const std::unordered_map<std::string, std::string>& cliDefs,
                                        const std::vector<std::string>& includePaths) {
    PreprocessContext ctx;
    for (const auto& def : cliDefs) {
        PpMacro macro;
        macro.replacement = def.second;
        ctx.defs[def.first] = std::move(macro);
    }
    for (const std::string& p : includePaths) ctx.includePaths.push_back(ppNormalizePath(p));
    return preprocessFileRecursive(inputPath, ctx);
}

// ----------------------------- lexer -----------------------------

enum class TokKind { End, Ident, Number, String, Symbol, Keyword };

struct Token {
    TokKind kind = TokKind::End;
    std::string text;
    std::string stringValue;
    std::string file;
    uint32_t uvalue = 0;
    uint64_t u64value = 0;
    float fvalue = 0.0f;
    double dvalue = 0.0;
    bool longDouble = false; // L suffix: binary64 here, whatever the literal policy
    NumKind numKind = NumKind::Int;
    uint8_t literalBits = 32;
    bool literalUnsigned = false;
    int line = 1;
    int col = 1;
};

class Lexer {
public:
    explicit Lexer(std::string src, std::string file = "")
        : src_(std::move(src)), file_(std::move(file)) {}

    std::vector<Token> lexAll() {
        std::vector<Token> out;
        for (;;) {
            Token t = nextToken();
            out.push_back(t);
            if (t.kind == TokKind::End) break;
        }
        return out;
    }

private:
    std::string src_;
    std::string file_;
    size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;

    char peek(size_t off = 0) const {
        size_t p = pos_ + off;
        return p < src_.size() ? src_[p] : '\0';
    }

    char get() {
        char c = peek();
        if (c == '\0') return c;
        pos_++;
        if (c == '\n') { line_++; col_ = 1; }
        else col_++;
        return c;
    }

    bool trySkipLineDirective() {
        if (peek() != '#') return false;
        size_t savedPos = pos_;
        int savedLine = line_;
        int savedCol = col_;
        std::string savedFile = file_;

        get();
        while (peek() == ' ' || peek() == '\t') get();
        std::string word;
        while (std::isalpha(static_cast<unsigned char>(peek()))) word.push_back(get());
        if (word != "line") {
            pos_ = savedPos;
            line_ = savedLine;
            col_ = savedCol;
            file_ = savedFile;
            return false;
        }

        while (peek() == ' ' || peek() == '\t') get();
        if (!std::isdigit(static_cast<unsigned char>(peek()))) {
            pos_ = savedPos;
            line_ = savedLine;
            col_ = savedCol;
            file_ = savedFile;
            return false;
        }
        uint32_t logicalLine = 0;
        while (std::isdigit(static_cast<unsigned char>(peek()))) {
            logicalLine = logicalLine * 10u + static_cast<uint32_t>(get() - '0');
        }
        while (peek() == ' ' || peek() == '\t') get();
        if (peek() == '"') {
            get();
            std::string logicalFile;
            while (peek() && peek() != '\n') {
                char c = get();
                if (c == '"') break;
                if (c == '\\' && peek()) c = get();
                logicalFile.push_back(c);
            }
            file_ = logicalFile;
        }
        while (peek() && peek() != '\n') get();
        if (logicalLine == 0) logicalLine = 1;
        line_ = static_cast<int>(logicalLine) - 1;
        if (peek() == '\n') get();
        else {
            line_ = static_cast<int>(logicalLine);
            col_ = 1;
        }
        return true;
    }

    void skipSpaceAndComments() {
        for (;;) {
            while (std::isspace(static_cast<unsigned char>(peek()))) get();
            if (trySkipLineDirective()) continue;
            if (peek() == '/' && peek(1) == '/') {
                while (peek() && peek() != '\n') get();
                continue;
            }
            if (peek() == '/' && peek(1) == '*') {
                get(); get();
                while (peek()) {
                    if (peek() == '*' && peek(1) == '/') { get(); get(); break; }
                    get();
                }
                continue;
            }
            break;
        }
    }

    static bool isIdentStart(char c) {
        return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
    }
    static bool isIdentChar(char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    }

    static std::string location(const Token& t) {
        std::ostringstream ss;
        if (!t.file.empty()) ss << t.file << ":";
        ss << t.line << ":" << t.col << ": ";
        return ss.str();
    }

    uint32_t readEscape(const Token& t) {
        char esc = get();
        switch (esc) {
            case 'a': return '\a';
            case 'b': return '\b';
            case 'f': return '\f';
            case 'n': return '\n';
            case 'r': return '\r';
            case 't': return '\t';
            case 'v': return '\v';
            case '\\': return '\\';
            case '\'': return '\'';
            case '"': return '"';
            case '?': return '?';
        }
        uint32_t value = 0;
        if (esc >= '0' && esc <= '7') {
            value = esc - '0';
            for (int n = 1; n < 3 && peek() >= '0' && peek() <= '7'; ++n)
                value = value * 8 + (get() - '0');
        } else if (esc == 'x') {
            if (!std::isxdigit(static_cast<unsigned char>(peek())))
                throw CompileError(location(t) + "expected hex digits after \\x");
            while (std::isxdigit(static_cast<unsigned char>(peek()))) {
                char h = get();
                value = value * 16 + (h <= '9' ? h - '0' : (h <= 'F' ? h - 'A' + 10 : h - 'a' + 10));
                if (value > 255) throw CompileError(location(t) + "escape exceeds 8-bit character range");
            }
        } else {
            throw CompileError(location(t) + "unknown escape sequence");
        }
        if (value > 255) throw CompileError(location(t) + "escape exceeds 8-bit character range");
        return value;
    }

    void setIntegerLiteralType(Token& t, uint64_t value, bool unsignedSuffix,
                               int longSuffixCount, bool decimal) {
        t.uvalue = static_cast<uint32_t>(value);
        t.u64value = value;
        const uint64_t intMax = std::numeric_limits<int32_t>::max();
        const uint64_t uintMax = std::numeric_limits<uint32_t>::max();
        const uint64_t longMax = std::numeric_limits<int64_t>::max();
        if (unsignedSuffix) {
            t.literalBits = (longSuffixCount || value > uintMax) ? 64 : 32;
            t.numKind = NumKind::UInt;
        } else if (decimal) {
            if (value > longMax) throw CompileError(location(t) + "decimal literal exceeds signed 64-bit range; use a U suffix");
            t.literalBits = (longSuffixCount || value > intMax) ? 64 : 32;
            t.numKind = NumKind::Int;
        } else {
            t.literalBits = (longSuffixCount || value > uintMax) ? 64 : 32;
            t.numKind = value <= (t.literalBits == 32 ? intMax : longMax) ? NumKind::Int : NumKind::UInt;
        }
        t.literalUnsigned = t.numKind == NumKind::UInt;
    }

    Token nextToken() {
        skipSpaceAndComments();
        Token t;
        t.file = file_;
        t.line = line_;
        t.col = col_;

        char c = peek();
        if (!c) {
            t.kind = TokKind::End;
            t.text = "<eof>";
            return t;
        }

        if (isIdentStart(c)) {
            std::string s;
            while (isIdentChar(peek())) s.push_back(get());
            static const std::set<std::string> keywords = {
                "int", "uint", "int8", "uint8", "int16", "uint16", "bool", "_Bool", "char",
                "int64", "uint64", "signed", "unsigned", "short", "long", "double",
                "float", "void", "struct", "union", "true", "false",
                "if", "else", "while", "for", "return", "break", "continue",
                "switch", "case", "default", "do", "goto", "extern", "__vmcc_word",
                "sizeof", "enum", "typedef", "const", "volatile", "static"
            };
            t.text = s;
            t.kind = keywords.count(s) ? TokKind::Keyword : TokKind::Ident;
            return t;
        }

        if (c == '\'') {
            get();
            uint32_t value = 0;
            if (peek() == '\0' || peek() == '\n') throw CompileError(location(t) + "unterminated character literal");
            if (peek() == '\\') {
                get();
                value = readEscape(t);
            } else {
                value = static_cast<unsigned char>(get());
            }
            if (peek() != '\'') {
                throw CompileError(location(t) + "character literal must contain one character");
            }
            get();
            t.kind = TokKind::Number;
            t.text = "<char>";
            t.uvalue = value & 0xFFu;
            t.u64value = t.uvalue;
            t.numKind = NumKind::Int;
            t.literalBits = 32;
            t.literalUnsigned = false;
            return t;
        }

        if (c == '"') {
            get();
            std::string value;
            for (;;) {
                if (peek() == '\0' || peek() == '\n') {
                    throw CompileError(location(t) + "unterminated string literal");
                }
                if (peek() == '"') {
                    get();
                    break;
                }

                uint32_t byte = 0;
                if (peek() == '\\') {
                    get();
                    if (peek() == '\0' || peek() == '\n') {
                        throw CompileError(location(t) + "unterminated string literal escape");
                    }
                    byte = readEscape(t);
                } else {
                    byte = static_cast<unsigned char>(get());
                }
                value.push_back(static_cast<char>(byte & 0xFFu));
            }
            t.kind = TokKind::String;
            t.text = "<string>";
            t.stringValue = std::move(value);
            return t;
        }

        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && std::isdigit(static_cast<unsigned char>(peek(1))))) {
            std::string s;
            bool isFloat = false;
            bool hasFloatSuffix = false;
            bool isUnsigned = false;
            int longSuffixCount = 0;
            auto readIntegerSuffix = [&]() {
                while (true) {
                    char p = peek();
                    if (p == 'u' || p == 'U') {
                        if (isUnsigned) throw CompileError(location(t) + "duplicate unsigned literal suffix");
                        isUnsigned = true;
                        s.push_back(get());
                        continue;
                    }
                    if (p == 'l' || p == 'L') {
                        if (longSuffixCount >= 2) throw CompileError(location(t) + "too many long literal suffixes");
                        char first = get();
                        s.push_back(first);
                        longSuffixCount++;
                        if ((peek() == 'l' || peek() == 'L') && longSuffixCount < 2) {
                            s.push_back(get());
                            longSuffixCount++;
                        }
                        continue;
                    }
                    break;
                }
            };

            if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
                s.push_back(get());
                s.push_back(get());
                while (std::isxdigit(static_cast<unsigned char>(peek()))) s.push_back(get());
                if (s.size() == 2) throw CompileError(location(t) + "expected hex digits after 0x");
                size_t digitEnd = s.size();
                readIntegerSuffix();
                std::string digits = s.substr(2, digitEnd - 2);
                unsigned long long v = 0;
                try {
                    v = std::stoull(digits, nullptr, 16);
                } catch (const std::out_of_range&) {
                    throw CompileError(location(t) + "hex literal is too large for uint64_t");
                }
                setIntegerLiteralType(t, v, isUnsigned, longSuffixCount, false);
            } else {
                while (std::isdigit(static_cast<unsigned char>(peek()))) s.push_back(get());
                if (peek() == '.') {
                    isFloat = true;
                    s.push_back(get());
                    while (std::isdigit(static_cast<unsigned char>(peek()))) s.push_back(get());
                }
                if (peek() == 'e' || peek() == 'E') {
                    isFloat = true;
                    s.push_back(get());
                    if (peek() == '+' || peek() == '-') s.push_back(get());
                    if (!std::isdigit(static_cast<unsigned char>(peek()))) throw CompileError(location(t) + "expected exponent digits");
                    while (std::isdigit(static_cast<unsigned char>(peek()))) s.push_back(get());
                }
                if (peek() == 'f' || peek() == 'F') { isFloat = true; hasFloatSuffix = true; s.push_back(get()); }
                else readIntegerSuffix();

                if (isFloat) {
                    if (isUnsigned) throw CompileError(location(t) + "floating literal cannot have an unsigned suffix");
                    if (longSuffixCount > 1 || (longSuffixCount != 0 && hasFloatSuffix)) {
                        throw CompileError(location(t) + "a floating literal takes one suffix: f for float or L for double");
                    }
                    t.longDouble = longSuffixCount == 1;
                    if (hasFloatSuffix) {
                        t.fvalue = std::strtof(s.c_str(), nullptr);
                        t.uvalue = floatBits(t.fvalue);
                        t.u64value = t.uvalue;
                        t.numKind = NumKind::Float;
                        t.literalBits = 32;
                    } else {
                        t.dvalue = std::strtod(s.c_str(), nullptr);
                        t.u64value = doubleBits(t.dvalue);
                        t.uvalue = static_cast<uint32_t>(t.u64value);
                        t.numKind = NumKind::Double;
                        t.literalBits = 64;
                    }
                } else {
                    size_t digitEnd = 0;
                    while (digitEnd < s.size() && std::isdigit(static_cast<unsigned char>(s[digitEnd]))) digitEnd++;
                    std::string digits = s.substr(0, digitEnd);
                    unsigned long long v = 0;
                    try {
                        int base = digits.size() > 1 && digits[0] == '0' ? 8 : 10;
                        size_t used = 0;
                        v = std::stoull(digits, &used, base);
                        if (used != digits.size()) throw CompileError(location(t) + "invalid digit in octal literal");
                    } catch (const std::out_of_range&) {
                        throw CompileError(location(t) + "integer literal is too large for uint64_t");
                    }
                    setIntegerLiteralType(t, v, isUnsigned, longSuffixCount, digits.size() == 1 || digits[0] != '0');
                }
            }
            t.kind = TokKind::Number;
            t.text = s;
            return t;
        }

        std::string three;
        three.push_back(c);
        three.push_back(peek(1));
        three.push_back(peek(2));
        if (three == "<<=" || three == ">>=" || three == "...") {
            get(); get(); get();
            t.kind = TokKind::Symbol;
            t.text = three;
            return t;
        }

        std::string two;
        two.push_back(c);
        two.push_back(peek(1));
        static const std::set<std::string> twoChar = {
            "==", "!=", "<=", ">=", "&&", "||", "++", "--", "<<", ">>", "->",
            "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="
        };
        if (twoChar.count(two)) {
            get(); get();
            t.kind = TokKind::Symbol;
            t.text = two;
            return t;
        }

        get();
        t.kind = TokKind::Symbol;
        t.text = std::string(1, c);
        return t;
    }
};

// ----------------------------- bytecode emitter -----------------------------

class ByteEmitter {
public:
    std::vector<uint8_t> code;

    uint32_t pc() const { return static_cast<uint32_t>(code.size()); }

    void markLabel(const std::string& label) {
        if (labels_.count(label)) throw CompileError("duplicate label: " + label);
        labels_[label] = pc();
    }

    void emitU8(uint8_t v) { code.push_back(v); }

    void emitU32(uint32_t u) {
        code.push_back(static_cast<uint8_t>((u >> 24) & 0xFF));
        code.push_back(static_cast<uint8_t>((u >> 16) & 0xFF));
        code.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
        code.push_back(static_cast<uint8_t>(u & 0xFF));
    }

    void emitU16(uint16_t u) {
        code.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
        code.push_back(static_cast<uint8_t>(u & 0xFF));
    }

    void emitI32(int32_t v) { emitU32(static_cast<uint32_t>(v)); }

    void emitAddrPatch(const std::string& label) {
        Patch p;
        p.pos = pc();
        p.label = label;
        patches_.push_back(p);
        emitU32(0);
    }

    void patchAll() {
        for (const Patch& p : patches_) {
            auto it = labels_.find(p.label);
            if (it == labels_.end()) throw CompileError("undefined function/label: " + p.label);
            uint32_t v = it->second;
            if (p.pos + 3 >= code.size()) throw CompileError("internal patch position out of range");
            code[p.pos + 0] = static_cast<uint8_t>((v >> 24) & 0xFF);
            code[p.pos + 1] = static_cast<uint8_t>((v >> 16) & 0xFF);
            code[p.pos + 2] = static_cast<uint8_t>((v >> 8) & 0xFF);
            code[p.pos + 3] = static_cast<uint8_t>(v & 0xFF);
        }
    }

    void emitStoreAbs(int src, uint32_t addr) {
        checkReg(src);
        emitU8(OP_STORE);
        emitU8(static_cast<uint8_t>(src));
        emitU32(addr);
    }

    void emitLoadAbs(int dst, uint32_t addr) {
        checkReg(dst);
        emitU8(OP_LOAD);
        emitU8(static_cast<uint8_t>(dst));
        emitU32(addr);
    }

    void emitMov(int src, int dst) {
        checkReg(src); checkReg(dst);
        if (src == dst) return;
        emitU8(OP_MOV); emitU8(static_cast<uint8_t>(src)); emitU8(static_cast<uint8_t>(dst));
    }

    void emitMovI(int dst, uint32_t imm) {
        checkReg(dst);
        emitU8(OP_MOVI); emitU8(static_cast<uint8_t>(dst)); emitU32(imm);
    }

    void emitMovI(int dst, int32_t imm) { emitMovI(dst, static_cast<uint32_t>(imm)); }

    void emitMovILabel(int dst, const std::string& label) {
        checkReg(dst);
        emitU8(OP_MOVI);
        emitU8(static_cast<uint8_t>(dst));
        emitAddrPatch(label);
    }

    uint32_t emitMovIPatch(int dst) {
        checkReg(dst);
        emitU8(OP_MOVI);
        emitU8(static_cast<uint8_t>(dst));
        uint32_t pos = pc();
        emitU32(0);
        return pos;
    }

    void patchU32(uint32_t pos, uint32_t value) {
        if (pos + 3 >= code.size()) throw CompileError("internal patch position out of range");
        code[pos + 0] = static_cast<uint8_t>((value >> 24) & 0xFF);
        code[pos + 1] = static_cast<uint8_t>((value >> 16) & 0xFF);
        code[pos + 2] = static_cast<uint8_t>((value >> 8) & 0xFF);
        code[pos + 3] = static_cast<uint8_t>(value & 0xFF);
    }

    void patchU16(uint32_t pos, uint16_t value) {
        if (pos + 1 >= code.size()) throw CompileError("internal patch position out of range");
        code[pos + 0] = static_cast<uint8_t>((value >> 8) & 0xFF);
        code[pos + 1] = static_cast<uint8_t>(value & 0xFF);
    }

    void emitBin(Opcode op, int a, int b, int dst) {
        checkReg(a); checkReg(b); checkReg(dst);
        emitU8(op); emitU8(static_cast<uint8_t>(a)); emitU8(static_cast<uint8_t>(b)); emitU8(static_cast<uint8_t>(dst));
    }

    void emitCmpRaw(const CType& t, int a, int b) {
        checkReg(a); checkReg(b);
        if (t.kind == TypeKind::Float) emitU8(OP_FCMP);
        else if (t.kind == TypeKind::UInt || t.kind == TypeKind::Pointer) emitU8(OP_UCMP);
        else emitU8(OP_SCMP);
        emitU8(static_cast<uint8_t>(a));
        emitU8(static_cast<uint8_t>(b));
    }

    void emitFlagToBool(CmpOp cmp, int dst) {
        checkReg(dst);
        switch (cmp) {
            case CMP_EQ: emitMov(REG_EQ_FLAG, dst); break;
            case CMP_GT: emitMov(REG_GT_FLAG, dst); break;
            case CMP_GE: emitMov(REG_GE_FLAG, dst); break;
            case CMP_NE: emitBoolNotFlag(REG_EQ_FLAG, dst); break;
            case CMP_LT: emitBoolNotFlag(REG_GE_FLAG, dst); break;
            case CMP_LE: emitBoolNotFlag(REG_GT_FLAG, dst); break;
            default: throw CompileError("internal error: invalid compare op");
        }
    }

    void emitBoolNotFlag(int flagReg, int dst) {
        checkReg(flagReg); checkReg(dst);
        emitMovI(REG_SCRATCH, 1u);
        emitU8(OP_XOR);
        emitU8(static_cast<uint8_t>(flagReg));
        emitU8(static_cast<uint8_t>(REG_SCRATCH));
        emitU8(static_cast<uint8_t>(dst));
    }

    void emitUnary(Opcode op, int src, int dst) {
        checkReg(src); checkReg(dst);
        emitU8(op); emitU8(static_cast<uint8_t>(src)); emitU8(static_cast<uint8_t>(dst));
    }

    void emitJmp(const std::string& label) { emitU8(OP_JMP); emitAddrPatch(label); }
    void emitJmpZ(int cond, const std::string& label) { checkReg(cond); emitU8(OP_JMPZ); emitU8(static_cast<uint8_t>(cond)); emitAddrPatch(label); }
    void emitJmpNZ(int cond, const std::string& label) { checkReg(cond); emitU8(OP_JMPNZ); emitU8(static_cast<uint8_t>(cond)); emitAddrPatch(label); }
    void emitCall(const std::string& label) { emitU8(OP_CALL); emitAddrPatch(label); }
    void emitJmpI(int addressReg) { checkReg(addressReg); emitU8(OP_JMPI); emitU8(static_cast<uint8_t>(addressReg)); }
    void emitRet() { emitU8(OP_RET); }
    uint32_t emitEnterPatch() { emitU8(OP_ENTER); uint32_t pos = pc(); emitU16(0); return pos; }
    void emitLeave() { emitU8(OP_LEAVE); }
    void emitHalt() { emitU8(OP_HALT); }
    void emitInc(int r) { checkReg(r); emitU8(OP_INC); emitU8(static_cast<uint8_t>(r)); }
    void emitDec(int r) { checkReg(r); emitU8(OP_DEC); emitU8(static_cast<uint8_t>(r)); }
    void emitMovMs(int dst) { checkReg(dst); emitU8(OP_MOVMS); emitU8(static_cast<uint8_t>(dst)); }
    void emitDrawBuff() { emitU8(OP_DRWBUFF); }
    void emitClearBuff(int colorReg) { checkReg(colorReg); emitU8(OP_CLRBUFF); emitU8(static_cast<uint8_t>(colorReg)); }
    void emitPutPixel(int pixelReg, int colorReg) { checkReg(pixelReg); checkReg(colorReg); emitU8(OP_PUTPXL); emitU8(static_cast<uint8_t>(pixelReg)); emitU8(static_cast<uint8_t>(colorReg)); }
    void emitVga4Present() { emitU8(OP_VGA4_PRESENT); }
    void emitVga4Clear(int colorReg) { checkReg(colorReg); emitU8(OP_VGA4_CLEAR); emitU8(static_cast<uint8_t>(colorReg)); }
    void emitVga4PutPixel(int x, int y, int c) {
        checkReg(x); checkReg(y); checkReg(c);
        emitU8(OP_VGA4_PUTPXL); emitU8(x); emitU8(y); emitU8(c);
    }
    void emitVga4FillRect(int x0, int y0, int x1, int y1, int c) {
        checkReg(x0); checkReg(y0); checkReg(x1); checkReg(y1); checkReg(c);
        emitU8(OP_VGA4_FILLRECT); emitU8(x0); emitU8(y0); emitU8(x1); emitU8(y1); emitU8(c);
    }
    void emitVga4DrawLine(int x0, int y0, int x1, int y1, int c) {
        checkReg(x0); checkReg(y0); checkReg(x1); checkReg(y1); checkReg(c);
        emitU8(OP_VGA4_DRWLN); emitU8(x0); emitU8(y0); emitU8(x1); emitU8(y1); emitU8(c);
    }
    void emitVga4PutGlyph(int x, int y, int glyphHeight, int glyphWidth, int glyphBase, int c) {
        checkReg(x); checkReg(y); checkReg(glyphHeight); checkReg(glyphWidth); checkReg(glyphBase); checkReg(c);
        emitU8(OP_VGA4_PUTGLYPH);
        emitU8(x); emitU8(y); emitU8(glyphHeight); emitU8(glyphWidth); emitU8(glyphBase); emitU8(c);
    }
    void emitFillRect2D(int x0, int y0, int x1, int y1, int c) {
        checkReg(x0); checkReg(y0); checkReg(x1); checkReg(y1); checkReg(c);
        emitU8(OP_FILLRECT2D);
        emitU8(static_cast<uint8_t>(x0));
        emitU8(static_cast<uint8_t>(y0));
        emitU8(static_cast<uint8_t>(x1));
        emitU8(static_cast<uint8_t>(y1));
        emitU8(static_cast<uint8_t>(c));
    }
    void emitFillRect2DTex(int x, int y, int height, int length, int texBase) {
        checkReg(x); checkReg(y); checkReg(height); checkReg(length); checkReg(texBase);
        emitU8(OP_FILLRECT2D_TEX);
        emitU8(static_cast<uint8_t>(x));
        emitU8(static_cast<uint8_t>(y));
        emitU8(static_cast<uint8_t>(height));
        emitU8(static_cast<uint8_t>(length));
        emitU8(static_cast<uint8_t>(texBase));
    }
    void emitFillRect2DTexMasking(int x, int y, int height, int length, int texBase, int alphaBase) {
        checkReg(x); checkReg(y); checkReg(height); checkReg(length); checkReg(texBase); checkReg(alphaBase);
        emitU8(OP_FILLRECT2D_TEX_MASKING);
        emitU8(static_cast<uint8_t>(x));
        emitU8(static_cast<uint8_t>(y));
        emitU8(static_cast<uint8_t>(height));
        emitU8(static_cast<uint8_t>(length));
        emitU8(static_cast<uint8_t>(texBase));
        emitU8(static_cast<uint8_t>(alphaBase));
    }
    void emitPutFont(int x, int y, int glyphHeight, int glyphLength, int glyphBase, int c) {
        checkReg(x); checkReg(y); checkReg(glyphHeight); checkReg(glyphLength); checkReg(glyphBase); checkReg(c);
        emitU8(OP_PUTFONT);
        emitU8(static_cast<uint8_t>(x));
        emitU8(static_cast<uint8_t>(y));
        emitU8(static_cast<uint8_t>(glyphHeight));
        emitU8(static_cast<uint8_t>(glyphLength));
        emitU8(static_cast<uint8_t>(glyphBase));
        emitU8(static_cast<uint8_t>(c));
    }
    void emitDrawLine(int x0, int y0, int x1, int y1, int c) {
        checkReg(x0); checkReg(y0); checkReg(x1); checkReg(y1); checkReg(c);
        emitU8(OP_DRWLN); emitU8(x0); emitU8(y0); emitU8(x1); emitU8(y1); emitU8(c);
    }
    void emitFillTri(int x0, int y0, int x1, int y1, int x2, int y2, int c) {
        checkReg(x0); checkReg(y0); checkReg(x1); checkReg(y1); checkReg(x2); checkReg(y2); checkReg(c);
        emitU8(OP_FILLTRI); emitU8(x0); emitU8(y0); emitU8(x1); emitU8(y1); emitU8(x2); emitU8(y2); emitU8(c);
    }
    void emitFillTriGouraud(int x0, int y0, int z0, int c0,
                            int x1, int y1, int z1, int c1,
                            int x2, int y2, int z2, int c2) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(c0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(c1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(c2);
        emitU8(OP_FILLTRI_GOURAUD);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(c0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(c1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(c2);
    }
    void emitFillTri3DZ(int x0, int y0, int z0,
                        int x1, int y1, int z1,
                        int x2, int y2, int z2,
                        int c, int transformBase) {
        checkReg(x0); checkReg(y0); checkReg(z0);
        checkReg(x1); checkReg(y1); checkReg(z1);
        checkReg(x2); checkReg(y2); checkReg(z2);
        checkReg(c); checkReg(transformBase);
        emitU8(OP_FILLTRI3D_Z);
        emitU8(x0); emitU8(y0); emitU8(z0);
        emitU8(x1); emitU8(y1); emitU8(z1);
        emitU8(x2); emitU8(y2); emitU8(z2);
        emitU8(c); emitU8(transformBase);
    }
    void emitFillTri3DGouraudZ(int x0, int y0, int z0, int c0,
                               int x1, int y1, int z1, int c1,
                               int x2, int y2, int z2, int c2,
                               int transformBase) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(c0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(c1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(c2);
        checkReg(transformBase);
        emitU8(OP_FILLTRI3D_GOURAUD_Z);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(c0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(c1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(c2);
        emitU8(transformBase);
    }
    void emitFillTri3DTexZ(int x0, int y0, int z0, int u0, int v0,
                           int x1, int y1, int z1, int u1, int v1,
                           int x2, int y2, int z2, int u2, int v2,
                           int texBase, int texW, int texH, int flags, int transformBase) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(u0); checkReg(v0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(u1); checkReg(v1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(u2); checkReg(v2);
        checkReg(texBase); checkReg(texW); checkReg(texH); checkReg(flags); checkReg(transformBase);
        emitU8(OP_FILLTRI3D_TEX_Z);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(u0); emitU8(v0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(u1); emitU8(v1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(u2); emitU8(v2);
        emitU8(texBase); emitU8(texW); emitU8(texH); emitU8(flags); emitU8(transformBase);
    }
    void emitFillTri3DTexZMask(int x0, int y0, int z0, int u0, int v0,
                               int x1, int y1, int z1, int u1, int v1,
                               int x2, int y2, int z2, int u2, int v2,
                               int texBase, int texW, int texH, int flags,
                               int transformBase, int maskBase) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(u0); checkReg(v0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(u1); checkReg(v1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(u2); checkReg(v2);
        checkReg(texBase); checkReg(texW); checkReg(texH); checkReg(flags);
        checkReg(transformBase); checkReg(maskBase);
        emitU8(OP_FILLTRI3D_TEX_Z_MASK);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(u0); emitU8(v0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(u1); emitU8(v1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(u2); emitU8(v2);
        emitU8(texBase); emitU8(texW); emitU8(texH); emitU8(flags);
        emitU8(transformBase); emitU8(maskBase);
    }
    void emitFillQuad3DZ(int x0, int y0, int z0,
                         int x1, int y1, int z1,
                         int x2, int y2, int z2,
                         int x3, int y3, int z3,
                         int c, int transformBase) {
        checkReg(x0); checkReg(y0); checkReg(z0);
        checkReg(x1); checkReg(y1); checkReg(z1);
        checkReg(x2); checkReg(y2); checkReg(z2);
        checkReg(x3); checkReg(y3); checkReg(z3);
        checkReg(c); checkReg(transformBase);
        emitU8(OP_FILLQUAD3D_Z);
        emitU8(x0); emitU8(y0); emitU8(z0);
        emitU8(x1); emitU8(y1); emitU8(z1);
        emitU8(x2); emitU8(y2); emitU8(z2);
        emitU8(x3); emitU8(y3); emitU8(z3);
        emitU8(c); emitU8(transformBase);
    }
    void emitFillQuad3DGouraudZ(int x0, int y0, int z0, int c0,
                                int x1, int y1, int z1, int c1,
                                int x2, int y2, int z2, int c2,
                                int x3, int y3, int z3, int c3,
                                int transformBase) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(c0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(c1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(c2);
        checkReg(x3); checkReg(y3); checkReg(z3); checkReg(c3);
        checkReg(transformBase);
        emitU8(OP_FILLQUAD3D_GOURAUD_Z);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(c0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(c1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(c2);
        emitU8(x3); emitU8(y3); emitU8(z3); emitU8(c3);
        emitU8(transformBase);
    }
    void emitFillQuad3DTexZ(int x0, int y0, int z0, int u0, int v0,
                            int x1, int y1, int z1, int u1, int v1,
                            int x2, int y2, int z2, int u2, int v2,
                            int x3, int y3, int z3, int u3, int v3,
                            int texBase, int texW, int texH, int flags, int transformBase,
                            Opcode opcode = OP_FILLQUAD3D_TEX_Z) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(u0); checkReg(v0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(u1); checkReg(v1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(u2); checkReg(v2);
        checkReg(x3); checkReg(y3); checkReg(z3); checkReg(u3); checkReg(v3);
        checkReg(texBase); checkReg(texW); checkReg(texH); checkReg(flags); checkReg(transformBase);
        emitU8(opcode);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(u0); emitU8(v0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(u1); emitU8(v1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(u2); emitU8(v2);
        emitU8(x3); emitU8(y3); emitU8(z3); emitU8(u3); emitU8(v3);
        emitU8(texBase); emitU8(texW); emitU8(texH); emitU8(flags); emitU8(transformBase);
    }
    void emitFillQuad3DTexZMask(int x0, int y0, int z0, int u0, int v0,
                                int x1, int y1, int z1, int u1, int v1,
                                int x2, int y2, int z2, int u2, int v2,
                                int x3, int y3, int z3, int u3, int v3,
                                int texBase, int texW, int texH, int flags,
                                int transformBase, int maskBase) {
        checkReg(x0); checkReg(y0); checkReg(z0); checkReg(u0); checkReg(v0);
        checkReg(x1); checkReg(y1); checkReg(z1); checkReg(u1); checkReg(v1);
        checkReg(x2); checkReg(y2); checkReg(z2); checkReg(u2); checkReg(v2);
        checkReg(x3); checkReg(y3); checkReg(z3); checkReg(u3); checkReg(v3);
        checkReg(texBase); checkReg(texW); checkReg(texH); checkReg(flags);
        checkReg(transformBase); checkReg(maskBase);
        emitU8(OP_FILLQUAD3D_TEX_Z_MASK);
        emitU8(x0); emitU8(y0); emitU8(z0); emitU8(u0); emitU8(v0);
        emitU8(x1); emitU8(y1); emitU8(z1); emitU8(u1); emitU8(v1);
        emitU8(x2); emitU8(y2); emitU8(z2); emitU8(u2); emitU8(v2);
        emitU8(x3); emitU8(y3); emitU8(z3); emitU8(u3); emitU8(v3);
        emitU8(texBase); emitU8(texW); emitU8(texH); emitU8(flags);
        emitU8(transformBase); emitU8(maskBase);
    }
    void emitRenderStat(int statReg, int destReg) {
        checkReg(statReg); checkReg(destReg);
        emitU8(OP_MOV_RENDER_STAT);
        emitU8(statReg); emitU8(destReg);
    }
    void emitSetRenderStats(int enabledReg) {
        checkReg(enabledReg);
        emitU8(OP_SET_RENDER_STATS);
        emitU8(enabledReg);
    }
    void emitFillPackedTerrainMeshList(int head, int p0Base, int p1Base, int nextBase,
                                       int meshLimit, int configBase,
                                       int topTexBase, int bottomTexBase, int sideTexBase,
                                       int transformBase) {
        checkReg(head); checkReg(p0Base); checkReg(p1Base); checkReg(nextBase);
        checkReg(meshLimit); checkReg(configBase);
        checkReg(topTexBase); checkReg(bottomTexBase); checkReg(sideTexBase);
        checkReg(transformBase);
        emitU8(OP_FILL_PACKED_TERRAIN_MESH_LIST);
        emitU8(static_cast<uint8_t>(head));
        emitU8(static_cast<uint8_t>(p0Base));
        emitU8(static_cast<uint8_t>(p1Base));
        emitU8(static_cast<uint8_t>(nextBase));
        emitU8(static_cast<uint8_t>(meshLimit));
        emitU8(static_cast<uint8_t>(configBase));
        emitU8(static_cast<uint8_t>(topTexBase));
        emitU8(static_cast<uint8_t>(bottomTexBase));
        emitU8(static_cast<uint8_t>(sideTexBase));
        emitU8(static_cast<uint8_t>(transformBase));

        // Native terrain submission populates these scratch registers and
        // reuses the existing tiled textured-quad rasterizer operand layout.
        for (int r = 1; r <= 25; ++r) emitU8(static_cast<uint8_t>(r));
    }
    void emitKbRx1(int scancodeReg, int keyDataReg, int pressedReg) {
        checkReg(scancodeReg); checkReg(keyDataReg); checkReg(pressedReg);
        emitU8(OP_KBRX1);
        emitU8(static_cast<uint8_t>(scancodeReg));
        emitU8(static_cast<uint8_t>(keyDataReg));
        emitU8(static_cast<uint8_t>(pressedReg));
    }
    void emitGpioMode(int pinReg, int modeReg) {
        checkReg(pinReg); checkReg(modeReg);
        emitU8(OP_GPIOMODE);
        emitU8(static_cast<uint8_t>(pinReg));
        emitU8(static_cast<uint8_t>(modeReg));
    }
    void emitGpioSet(int pinReg, int valueReg) {
        checkReg(pinReg); checkReg(valueReg);
        emitU8(OP_GPIOSET);
        emitU8(static_cast<uint8_t>(pinReg));
        emitU8(static_cast<uint8_t>(valueReg));
    }
    void emitFilePathOp(Opcode op, int pathBase, int pathLen, int storage, int dst) {
        checkReg(pathBase); checkReg(pathLen); checkReg(storage); checkReg(dst);
        emitU8(op);
        emitU8(static_cast<uint8_t>(pathBase));
        emitU8(static_cast<uint8_t>(pathLen));
        emitU8(static_cast<uint8_t>(storage));
        emitU8(static_cast<uint8_t>(dst));
    }
    void emitFileTransfer(Opcode op, int pathBase, int pathLen, int storage,
                          int byteLen, int memBase, int fileOffset, int dst) {
        checkReg(pathBase); checkReg(pathLen); checkReg(storage); checkReg(byteLen);
        checkReg(memBase); checkReg(fileOffset); checkReg(dst);
        emitU8(op);
        emitU8(static_cast<uint8_t>(pathBase));
        emitU8(static_cast<uint8_t>(pathLen));
        emitU8(static_cast<uint8_t>(storage));
        emitU8(static_cast<uint8_t>(byteLen));
        emitU8(static_cast<uint8_t>(memBase));
        emitU8(static_cast<uint8_t>(fileOffset));
        emitU8(static_cast<uint8_t>(dst));
    }
    void emitDirEntry(int dirBase, int dirLen, int storage, int entryIndex,
                      int outputBase, int outputMaxLen, int nameLenDst,
                      int typeDst, int statusDst) {
        checkReg(dirBase); checkReg(dirLen); checkReg(storage); checkReg(entryIndex); checkReg(outputBase);
        checkReg(outputMaxLen); checkReg(nameLenDst); checkReg(typeDst); checkReg(statusDst);
        emitU8(OP_DIR_ENTRY);
        emitU8(static_cast<uint8_t>(dirBase));
        emitU8(static_cast<uint8_t>(dirLen));
        emitU8(static_cast<uint8_t>(storage));
        emitU8(static_cast<uint8_t>(entryIndex));
        emitU8(static_cast<uint8_t>(outputBase));
        emitU8(static_cast<uint8_t>(outputMaxLen));
        emitU8(static_cast<uint8_t>(nameLenDst));
        emitU8(static_cast<uint8_t>(typeDst));
        emitU8(static_cast<uint8_t>(statusDst));
    }
    void emitRunProg(int filenameBase, int filenameLen, int location) {
        checkReg(filenameBase); checkReg(filenameLen); checkReg(location);
        emitU8(OP_RUNPROG);
        emitU8(static_cast<uint8_t>(filenameBase));
        emitU8(static_cast<uint8_t>(filenameLen));
        emitU8(static_cast<uint8_t>(location));
    }

    void emitSdMount(int dst) {
        checkReg(dst);
        emitU8(OP_SDMOUNT);
        emitU8(static_cast<uint8_t>(dst));
    }

    void emitPush(int src) {
        checkReg(src);
        emitU8(OP_PUSH);
        emitU8(static_cast<uint8_t>(src));
    }

    void emitPop(int dst) {
        checkReg(dst);
        emitU8(OP_POP);
        emitU8(static_cast<uint8_t>(dst));
    }

    void emitLoadI(int dst, int addrReg) {
        checkReg(dst); checkReg(addrReg);
        emitU8(OP_LOADI); emitU8(static_cast<uint8_t>(dst)); emitU8(static_cast<uint8_t>(addrReg));
    }

    void emitStoreI(int addrReg, int src) {
        checkReg(addrReg); checkReg(src);
        emitU8(OP_STOREI); emitU8(static_cast<uint8_t>(addrReg)); emitU8(static_cast<uint8_t>(src));
    }

private:
    struct Patch { uint32_t pos; std::string label; };
    std::unordered_map<std::string, uint32_t> labels_;
    std::vector<Patch> patches_;

    static void checkReg(int r) {
        if (r < 0 || r > 36) {
            std::ostringstream ss;
            ss << "internal error: register " << r << " out of range";
            throw CompileError(ss.str());
        }
    }
};

// ----------------------------- bytecode optimizer -----------------------------

static uint32_t readU32BE(const std::vector<uint8_t>& code, uint32_t pos) {
    if (pos + 3 >= code.size()) throw CompileError("internal optimizer read out of range");
    return (static_cast<uint32_t>(code[pos]) << 24) |
           (static_cast<uint32_t>(code[pos + 1]) << 16) |
           (static_cast<uint32_t>(code[pos + 2]) << 8) |
           static_cast<uint32_t>(code[pos + 3]);
}

static void writeU32BE(std::vector<uint8_t>& code, uint32_t pos, uint32_t value) {
    if (pos + 3 >= code.size()) throw CompileError("internal optimizer write out of range");
    code[pos + 0] = static_cast<uint8_t>((value >> 24) & 0xFF);
    code[pos + 1] = static_cast<uint8_t>((value >> 16) & 0xFF);
    code[pos + 2] = static_cast<uint8_t>((value >> 8) & 0xFF);
    code[pos + 3] = static_cast<uint8_t>(value & 0xFF);
}

static uint32_t vmInstructionLength(const std::vector<uint8_t>& code, uint32_t pc) {
    if (pc >= code.size()) throw CompileError("internal optimizer PC out of range");
    uint8_t op = code[pc];
    switch (op) {
        case OP_STORE:
        case OP_LOAD:
            return 6;
        case OP_MOV:
            return 3;
        case OP_MOVI:
            return 6;
        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
        case OP_UDIV:
        case OP_SDIV:
        case OP_ADDF:
        case OP_SUBF:
        case OP_MULF:
        case OP_DIVF:
        case OP_SHL:
        case OP_USHR:
        case OP_SSHR:
        case OP_UMOD:
        case OP_SMOD:
        case OP_AND:
        case OP_OR:
        case OP_XOR:
            return 4;
        case OP_UCMP:
        case OP_SCMP:
        case OP_FCMP:
        case OP_NOT:
        case OP_UITOF:
        case OP_SITOF:
        case OP_FTOUI:
        case OP_FTOSI:
        case OP_SINF:
        case OP_COSF:
        case OP_MOV_RENDER_STAT:
        case OP_LOADI:
        case OP_STOREI:
            return 3;
        case OP_JMP:
        case OP_CALL:
            return 5;
        case OP_JMPZ:
        case OP_JMPNZ:
            return 6;
        case OP_DRWBUFF:
        case OP_HALT:
        case OP_VGA4_PRESENT:
        case OP_LEAVE:
        case OP_RET:
            return 1;
        case OP_PUTPXL:
            return 3;
        case OP_KBRX1:
            return 4;
        case OP_DRWLN:
        case OP_FILLRECT2D:
        case OP_FILLRECT2D_TEX:
        case OP_VGA4_FILLRECT:
        case OP_VGA4_DRWLN:
            return 6;
        case OP_CLRBUFF:
        case OP_INC:
        case OP_DEC:
        case OP_MOVMS:
        case OP_MOVRNDI:
        case OP_PUSH:
        case OP_POP:
        case OP_SET_RENDER_STATS:
        case OP_JMPI:
        case OP_VGA4_CLEAR:
        case OP_SDMOUNT:
            return 2;
        case OP_FILLTRI:
            return 8;
        case OP_GPIOMODE:
        case OP_GPIOSET:
            return 3;
        case OP_ENTER:
            return 3;
        case OP_FILLTRI_GOURAUD:
            return 13;
        case OP_FILLTRI3D_Z:
            return 12;
        case OP_FILLQUAD3D_Z:
            return 15;
        case OP_FILLQUAD3D_GOURAUD_Z:
            return 18;
        case OP_FILLTRI3D_GOURAUD_Z:
            return 14;
        case OP_FILLTRI3D_TEX_Z:
            return 21;
        case OP_FILLTRI3D_TEX_Z_MASK:
            return 22;
        case OP_FILLQUAD3D_TEX_Z:
        case OP_FILLQUAD3D_TEX_Z_TILED:
            return 26;
        case OP_FILLQUAD3D_TEX_Z_MASK:
            return 27;
        case OP_FILE_EXIST:
        case OP_FILE_DEL:
        case OP_FILE_MAKE:
        case OP_FILE_SIZE:
        case OP_DIR_MAKE:
        case OP_DIR_DEL:
            return 5;
        case OP_FILE_RD:
        case OP_FILE_WR:
            return 8;
        case OP_DIR_ENTRY:
            return 10;
        case OP_FILLRECT2D_TEX_MASKING:
        case OP_PUTFONT:
        case OP_VGA4_PUTGLYPH:
            return 7;
        case OP_VGA4_PUTPXL:
        case OP_RUNPROG:
            return 4;
        case OP_FILL_PACKED_TERRAIN_MESH_LIST:
            return 36;
        default: {
            std::ostringstream ss;
            ss << "internal optimizer found unknown opcode 0x"
               << std::uppercase << std::hex << static_cast<int>(op)
               << " at byte " << std::dec << pc;
            throw CompileError(ss.str());
        }
    }
}

static constexpr size_t VM_REG_COUNT = REG_FP + 1;

static bool isTerminalOpcode(uint8_t op) {
    return op == OP_JMP || op == OP_RET || op == OP_HALT;
}

static bool isTemporaryRegister(uint8_t r) {
    return r >= REG_TMP_FIRST && r <= REG_TMP_LAST;
}

struct RegAccess {
    std::array<bool, VM_REG_COUNT> reads{};
    std::array<bool, VM_REG_COUNT> writes{};
    bool pure = false;
};

static void markReg(std::array<bool, VM_REG_COUNT>& regs, uint8_t r) {
    if (r < VM_REG_COUNT) regs[r] = true;
}

static void markRegRange(std::array<bool, VM_REG_COUNT>& regs, const std::vector<uint8_t>& code, uint32_t pc, uint32_t first, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) markReg(regs, code[pc + first + i]);
}

static void markAllRegs(std::array<bool, VM_REG_COUNT>& regs) {
    regs.fill(true);
}

static bool isPureBinaryOpcode(uint8_t op) {
    switch (op) {
        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
        case OP_UDIV:
        case OP_SDIV:
        case OP_ADDF:
        case OP_SUBF:
        case OP_MULF:
        case OP_DIVF:
        case OP_SHL:
        case OP_USHR:
        case OP_SSHR:
        case OP_UMOD:
        case OP_SMOD:
        case OP_AND:
        case OP_OR:
        case OP_XOR:
            return true;
        default:
            return false;
    }
}

static bool isPureUnaryOpcode(uint8_t op) {
    switch (op) {
        case OP_NOT:
        case OP_UITOF:
        case OP_SITOF:
        case OP_FTOUI:
        case OP_FTOSI:
        case OP_SINF:
        case OP_COSF:
            return true;
        default:
            return false;
    }
}

static RegAccess analyzeRegAccess(const std::vector<uint8_t>& code, uint32_t pc) {
    RegAccess a;
    uint8_t op = code[pc];

    if (isPureBinaryOpcode(op)) {
        markReg(a.reads, code[pc + 1]);
        markReg(a.reads, code[pc + 2]);
        markReg(a.writes, code[pc + 3]);
        a.pure = true;
        return a;
    }

    if (isPureUnaryOpcode(op)) {
        markReg(a.reads, code[pc + 1]);
        markReg(a.writes, code[pc + 2]);
        a.pure = true;
        return a;
    }

    switch (op) {
        case OP_STORE:
            markReg(a.reads, code[pc + 1]);
            break;
        case OP_LOAD:
            markReg(a.writes, code[pc + 1]);
            break;
        case OP_MOV:
            markReg(a.reads, code[pc + 1]);
            markReg(a.writes, code[pc + 2]);
            a.pure = true;
            break;
        case OP_MOVI:
            markReg(a.writes, code[pc + 1]);
            a.pure = true;
            break;
        case OP_UCMP:
        case OP_SCMP:
        case OP_FCMP:
            markReg(a.reads, code[pc + 1]);
            markReg(a.reads, code[pc + 2]);
            markReg(a.writes, REG_EQ_FLAG);
            markReg(a.writes, REG_GT_FLAG);
            markReg(a.writes, REG_GE_FLAG);
            a.pure = true;
            break;
        case OP_JMPZ:
        case OP_JMPNZ:
            markReg(a.reads, code[pc + 1]);
            break;
        case OP_PUTPXL:
            markRegRange(a.reads, code, pc, 1, 2);
            break;
        case OP_KBRX1:
            markReg(a.reads, code[pc + 1]);
            markReg(a.writes, code[pc + 2]);
            markReg(a.writes, code[pc + 3]);
            break;
        case OP_DRWLN:
        case OP_FILLRECT2D:
        case OP_FILLRECT2D_TEX:
        case OP_VGA4_FILLRECT:
        case OP_VGA4_DRWLN:
            markRegRange(a.reads, code, pc, 1, 5);
            break;
        case OP_CLRBUFF:
        case OP_PUSH:
        case OP_SET_RENDER_STATS:
        case OP_JMPI:
        case OP_VGA4_CLEAR:
            markReg(a.reads, code[pc + 1]);
            break;
        case OP_INC:
        case OP_DEC:
            markReg(a.reads, code[pc + 1]);
            markReg(a.writes, code[pc + 1]);
            a.pure = true;
            break;
        case OP_MOVMS:
        case OP_MOVRNDI:
        case OP_POP:
        case OP_SDMOUNT:
            markReg(a.writes, code[pc + 1]);
            break;
        case OP_LOADI:
            markReg(a.writes, code[pc + 1]);
            markReg(a.reads, code[pc + 2]);
            break;
        case OP_STOREI:
            markReg(a.reads, code[pc + 1]);
            markReg(a.reads, code[pc + 2]);
            break;
        case OP_GPIOMODE:
        case OP_GPIOSET:
            markRegRange(a.reads, code, pc, 1, 2);
            break;
        case OP_VGA4_PUTPXL:
            markRegRange(a.reads, code, pc, 1, 3);
            break;
        case OP_ENTER:
            markReg(a.reads, REG_SP);
            markReg(a.writes, REG_SP);
            markReg(a.writes, REG_FP);
            break;
        case OP_LEAVE:
            markReg(a.reads, REG_FP);
            markReg(a.writes, REG_SP);
            markReg(a.writes, REG_FP);
            break;
        case OP_RET:
        case OP_HALT:
            markReg(a.reads, REG_RET);
            break;
        case OP_CALL:
            markAllRegs(a.reads);
            markAllRegs(a.writes);
            break;
        case OP_FILLTRI:
            markRegRange(a.reads, code, pc, 1, 7);
            break;
        case OP_FILLTRI_GOURAUD:
            markRegRange(a.reads, code, pc, 1, 12);
            break;
        case OP_FILLTRI3D_Z:
            markRegRange(a.reads, code, pc, 1, 11);
            break;
        case OP_FILLQUAD3D_Z:
            markRegRange(a.reads, code, pc, 1, 14);
            break;
        case OP_FILLTRI3D_GOURAUD_Z:
            markRegRange(a.reads, code, pc, 1, 13);
            break;
        case OP_FILLQUAD3D_GOURAUD_Z:
            markRegRange(a.reads, code, pc, 1, 17);
            break;
        case OP_FILLTRI3D_TEX_Z:
            markRegRange(a.reads, code, pc, 1, 20);
            break;
        case OP_FILLTRI3D_TEX_Z_MASK:
            markRegRange(a.reads, code, pc, 1, 21);
            break;
        case OP_FILLQUAD3D_TEX_Z:
        case OP_FILLQUAD3D_TEX_Z_TILED:
            markRegRange(a.reads, code, pc, 1, 25);
            break;
        case OP_FILLQUAD3D_TEX_Z_MASK:
            markRegRange(a.reads, code, pc, 1, 26);
            break;
        case OP_MOV_RENDER_STAT:
            markReg(a.reads, code[pc + 1]);
            markReg(a.writes, code[pc + 2]);
            break;
        case OP_FILE_EXIST:
        case OP_FILE_DEL:
        case OP_FILE_MAKE:
        case OP_FILE_SIZE:
        case OP_DIR_MAKE:
        case OP_DIR_DEL:
            markRegRange(a.reads, code, pc, 1, 3);
            markReg(a.writes, code[pc + 4]);
            break;
        case OP_FILE_RD:
        case OP_FILE_WR:
            markRegRange(a.reads, code, pc, 1, 6);
            markReg(a.writes, code[pc + 7]);
            break;
        case OP_DIR_ENTRY:
            markRegRange(a.reads, code, pc, 1, 6);
            markReg(a.writes, code[pc + 7]);
            markReg(a.writes, code[pc + 8]);
            markReg(a.writes, code[pc + 9]);
            break;
        case OP_FILLRECT2D_TEX_MASKING:
        case OP_PUTFONT:
        case OP_VGA4_PUTGLYPH:
            markRegRange(a.reads, code, pc, 1, 6);
            break;
        case OP_RUNPROG:
            markRegRange(a.reads, code, pc, 1, 3);
            break;
        case OP_FILL_PACKED_TERRAIN_MESH_LIST:
            markRegRange(a.reads, code, pc, 1, 35);
            break;
        default:
            break;
    }

    return a;
}

static bool hasOnlyDeadTemporaryWrites(const RegAccess& access, const std::array<bool, VM_REG_COUNT>& live) {
    if (!access.pure) return false;
    bool hasWrite = false;
    for (size_t r = 0; r < VM_REG_COUNT; ++r) {
        if (!access.writes[r]) continue;
        hasWrite = true;
        if (!isTemporaryRegister(static_cast<uint8_t>(r)) || live[r]) return false;
    }
    return hasWrite;
}

static void applyRegAccessToLiveSet(const RegAccess& access, std::array<bool, VM_REG_COUNT>& live) {
    for (size_t r = 0; r < VM_REG_COUNT; ++r) {
        if (access.writes[r]) live[r] = false;
    }
    for (size_t r = 0; r < VM_REG_COUNT; ++r) {
        if (access.reads[r]) live[r] = true;
    }
}

static std::vector<uint8_t> makeJumpInstruction(uint32_t target) {
    std::vector<uint8_t> bytes(5, 0);
    bytes[0] = OP_JMP;
    writeU32BE(bytes, 1, target);
    return bytes;
}

static std::vector<uint8_t> makeMovInstruction(uint8_t src, uint8_t dst) {
    return std::vector<uint8_t>{OP_MOV, src, dst};
}

static uint32_t vmTruncDivS32Const(uint32_t aRaw, uint32_t bRaw) {
    int32_t a = static_cast<int32_t>(aRaw);
    int32_t b = static_cast<int32_t>(bRaw);
    if (b == 0 || (a == std::numeric_limits<int32_t>::min() && b == -1)) return 0u;
    return static_cast<uint32_t>(a / b);
}

static uint32_t vmTruncModS32Const(uint32_t aRaw, uint32_t bRaw) {
    int32_t a = static_cast<int32_t>(aRaw);
    int32_t b = static_cast<int32_t>(bRaw);
    if (b == 0 || (a == std::numeric_limits<int32_t>::min() && b == -1)) return 0u;
    int32_t q = a / b;
    return static_cast<uint32_t>(a - q * b);
}

static std::vector<uint8_t> optimizeBytecode(const std::vector<uint8_t>& code, int optimizationLevel) {
    struct Instr {
        uint32_t pc = 0;
        uint32_t len = 0;
        bool remove = false;
        std::vector<uint8_t> replacement;
    };

    std::vector<Instr> instrs;
    std::unordered_map<uint32_t, size_t> instrByPc;
    std::set<uint32_t> rawBranchTargets;
    std::set<uint32_t> callTargets;
    for (uint32_t pc = 0; pc < code.size();) {
        uint32_t len = vmInstructionLength(code, pc);
        if (len == 0 || pc > code.size() - len) throw CompileError("internal optimizer instruction length out of range");
        uint8_t op = code[pc];
        if (op == OP_JMP) {
            uint32_t target = readU32BE(code, pc + 1);
            if (target > code.size()) throw CompileError("internal optimizer branch target out of range");
            rawBranchTargets.insert(target);
        } else if (op == OP_CALL) {
            uint32_t target = readU32BE(code, pc + 1);
            if (target > code.size()) throw CompileError("internal optimizer branch target out of range");
            callTargets.insert(target);
        } else if (op == OP_JMPZ || op == OP_JMPNZ) {
            uint32_t target = readU32BE(code, pc + 2);
            if (target > code.size()) throw CompileError("internal optimizer branch target out of range");
            rawBranchTargets.insert(target);
        }
        instrByPc[pc] = instrs.size();
        instrs.push_back(Instr{pc, len, false, {}});
        pc += len;
    }

    if (optimizationLevel <= 0) return code;

    auto resolveJumpTarget = [&](uint32_t target) -> uint32_t {
        std::set<uint32_t> seen;
        for (int depth = 0; depth < 64; ++depth) {
            auto it = instrByPc.find(target);
            if (it == instrByPc.end()) break;
            uint32_t pc = instrs[it->second].pc;
            if (code[pc] != OP_JMP) break;
            if (!seen.insert(pc).second) break;
            uint32_t nextTarget = readU32BE(code, pc + 1);
            if (nextTarget > code.size()) throw CompileError("internal optimizer branch target out of range");
            target = nextTarget;
        }
        return target;
    };

    std::set<uint32_t> targets = callTargets;
    for (uint32_t target : rawBranchTargets) targets.insert(resolveJumpTarget(target));

    auto branchTargetFor = [&](const Instr& ins) -> uint32_t {
        uint8_t op = code[ins.pc];
        if (op == OP_JMP || op == OP_CALL) return readU32BE(code, ins.pc + 1);
        if (op == OP_JMPZ || op == OP_JMPNZ) return readU32BE(code, ins.pc + 2);
        return code.size();
    };

    std::unordered_map<uint32_t, std::vector<uint32_t>> incomingBranches;
    for (const Instr& ins : instrs) {
        uint8_t op = code[ins.pc];
        if (op == OP_JMP || op == OP_JMPZ || op == OP_JMPNZ) {
            incomingBranches[resolveJumpTarget(branchTargetFor(ins))].push_back(ins.pc);
        }
    }

    for (size_t i = 0; i < instrs.size(); ++i) {
        const Instr& ins = instrs[i];
        uint8_t op = code[ins.pc];
        bool isTarget = targets.count(ins.pc) != 0;
        uint32_t nextPc = ins.pc + ins.len;

        if (!isTarget && op == OP_MOV && code[ins.pc + 1] == code[ins.pc + 2]) {
            instrs[i].remove = true;
            continue;
        }

        if (!isTarget && op == OP_JMP && resolveJumpTarget(readU32BE(code, ins.pc + 1)) == nextPc) {
            instrs[i].remove = true;
            continue;
        }

        if (!isTarget && (op == OP_JMPZ || op == OP_JMPNZ) && resolveJumpTarget(readU32BE(code, ins.pc + 2)) == nextPc) {
            instrs[i].remove = true;
            continue;
        }

        if (!isTarget && (op == OP_JMPZ || op == OP_JMPNZ) && i > 0) {
            const Instr& prev = instrs[i - 1];
            uint8_t condReg = code[ins.pc + 1];
            if (!prev.remove && targets.count(prev.pc) == 0 && code[prev.pc] == OP_MOVI && code[prev.pc + 1] == condReg) {
                uint32_t cond = readU32BE(code, prev.pc + 2);
                bool taken = (op == OP_JMPZ) ? (cond == 0) : (cond != 0);
                // Folding a branch does not prove its condition register dead:
                // short-circuit results may read it at the destination. Leave
                // removal of the MOVI to the liveness pass.
                if (taken) instrs[i].replacement = makeJumpInstruction(readU32BE(code, ins.pc + 2));
                else instrs[i].remove = true;
                continue;
            }
        }

        if (!isTarget && op == OP_MOVI && i + 1 < instrs.size()) {
            const Instr& next = instrs[i + 1];
            if (targets.count(next.pc) == 0 && code[next.pc] == OP_MOVI && code[ins.pc + 1] == code[next.pc + 1]) {
                instrs[i].remove = true;
                continue;
            }
        }

        if (!isTarget && op == OP_MOV && i > 0) {
            const Instr& prev = instrs[i - 1];
            if (!prev.remove && code[prev.pc] == OP_MOV &&
                code[prev.pc + 1] == code[ins.pc + 2] &&
                code[prev.pc + 2] == code[ins.pc + 1]) {
                instrs[i].remove = true;
                continue;
            }
        }
    }

    if (optimizationLevel >= 3) {
        struct VmBlockIr {
            uint32_t startPc = 0;
            std::vector<size_t> instrIndices;
            std::vector<size_t> succs;
            std::vector<size_t> preds;
            bool reachable = false;
        };

        struct KnownValue {
            bool known = false;
            uint32_t value = 0;
        };

        using KnownState = std::array<KnownValue, VM_REG_COUNT>;

        auto unknownState = []() {
            KnownState s{};
            return s;
        };

        auto statesEqual = [](const KnownState& a, const KnownState& b) {
            for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                if (a[r].known != b[r].known) return false;
                if (a[r].known && a[r].value != b[r].value) return false;
            }
            return true;
        };

        auto meetKnownStates = [](const KnownState& a, const KnownState& b) {
            KnownState out{};
            for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                if (a[r].known && b[r].known && a[r].value == b[r].value) out[r] = a[r];
            }
            return out;
        };

        auto effectiveBytes = [&](size_t idx) -> const std::vector<uint8_t>* {
            return instrs[idx].replacement.empty() ? nullptr : &instrs[idx].replacement;
        };

        auto effectiveOp = [&](size_t idx) -> uint8_t {
            const std::vector<uint8_t>* replacement = effectiveBytes(idx);
            return replacement ? (*replacement)[0] : code[instrs[idx].pc];
        };

        auto effectiveRegAccess = [&](size_t idx) -> RegAccess {
            const std::vector<uint8_t>* replacement = effectiveBytes(idx);
            if (replacement) return analyzeRegAccess(*replacement, 0);
            return analyzeRegAccess(code, instrs[idx].pc);
        };

        auto nextActivePcAtOrAfter = [&](uint32_t pc) -> uint32_t {
            for (const Instr& ins : instrs) {
                if (!ins.remove && ins.pc >= pc) return ins.pc;
            }
            return static_cast<uint32_t>(code.size());
        };

        auto effectiveBranchTarget = [&](size_t idx) -> uint32_t {
            const std::vector<uint8_t>* replacement = effectiveBytes(idx);
            uint8_t op = effectiveOp(idx);
            if (replacement) {
                if (op == OP_JMP || op == OP_CALL) return readU32BE(*replacement, 1);
                if (op == OP_JMPZ || op == OP_JMPNZ) return readU32BE(*replacement, 2);
                return static_cast<uint32_t>(code.size());
            }
            return branchTargetFor(instrs[idx]);
        };

        auto buildFunctionBlockIr = [&]() {
            std::set<uint32_t> leaders;
            uint32_t firstPc = nextActivePcAtOrAfter(0);
            if (firstPc < code.size()) leaders.insert(firstPc);
            for (uint32_t target : callTargets) {
                uint32_t pc = nextActivePcAtOrAfter(target);
                if (pc < code.size()) leaders.insert(pc);
            }

            for (size_t i = 0; i < instrs.size(); ++i) {
                if (instrs[i].remove) continue;
                uint8_t op = effectiveOp(i);
                uint32_t pc = instrs[i].pc;
                if (targets.count(pc) != 0) leaders.insert(pc);
                if (op == OP_JMP || op == OP_JMPZ || op == OP_JMPNZ) {
                    uint32_t target = nextActivePcAtOrAfter(resolveJumpTarget(effectiveBranchTarget(i)));
                    if (target < code.size()) leaders.insert(target);
                }
                if (op == OP_JMP || op == OP_JMPZ || op == OP_JMPNZ ||
                    op == OP_RET || op == OP_HALT) {
                    uint32_t fallthrough = nextActivePcAtOrAfter(pc + instrs[i].len);
                    if (fallthrough < code.size()) leaders.insert(fallthrough);
                }
            }

            std::vector<VmBlockIr> blocks;
            std::unordered_map<uint32_t, size_t> blockByStart;
            for (size_t i = 0; i < instrs.size(); ++i) {
                if (instrs[i].remove) continue;
                uint32_t pc = instrs[i].pc;
                if (blocks.empty() || leaders.count(pc) != 0) {
                    VmBlockIr b;
                    b.startPc = pc;
                    blockByStart[pc] = blocks.size();
                    blocks.push_back(std::move(b));
                }
                blocks.back().instrIndices.push_back(i);
            }

            auto addSuccForPc = [&](size_t from, uint32_t targetPc) {
                targetPc = nextActivePcAtOrAfter(targetPc);
                auto it = blockByStart.find(targetPc);
                if (it == blockByStart.end()) return;
                size_t to = it->second;
                for (size_t existing : blocks[from].succs) {
                    if (existing == to) return;
                }
                blocks[from].succs.push_back(to);
            };

            for (size_t bi = 0; bi < blocks.size(); ++bi) {
                if (blocks[bi].instrIndices.empty()) continue;
                size_t lastIdx = blocks[bi].instrIndices.back();
                uint8_t op = effectiveOp(lastIdx);
                uint32_t nextPc = instrs[lastIdx].pc + instrs[lastIdx].len;
                if (op == OP_JMP) {
                    addSuccForPc(bi, resolveJumpTarget(effectiveBranchTarget(lastIdx)));
                } else if (op == OP_JMPZ || op == OP_JMPNZ) {
                    addSuccForPc(bi, resolveJumpTarget(effectiveBranchTarget(lastIdx)));
                    addSuccForPc(bi, nextPc);
                } else if (op != OP_RET && op != OP_HALT) {
                    addSuccForPc(bi, nextPc);
                }
            }

            for (size_t bi = 0; bi < blocks.size(); ++bi) {
                for (size_t succ : blocks[bi].succs) blocks[succ].preds.push_back(bi);
            }
            return blocks;
        };

        auto markReachableBlocks = [&](std::vector<VmBlockIr>& blocks) {
            std::unordered_map<uint32_t, size_t> blockByStart;
            for (size_t bi = 0; bi < blocks.size(); ++bi) blockByStart[blocks[bi].startPc] = bi;

            std::vector<size_t> work;
            auto pushRoot = [&](uint32_t pc) {
                pc = nextActivePcAtOrAfter(pc);
                auto it = blockByStart.find(pc);
                if (it == blockByStart.end()) return;
                if (blocks[it->second].reachable) return;
                blocks[it->second].reachable = true;
                work.push_back(it->second);
            };

            pushRoot(0);
            for (uint32_t target : callTargets) pushRoot(target);

            while (!work.empty()) {
                size_t bi = work.back();
                work.pop_back();
                for (size_t succ : blocks[bi].succs) {
                    if (blocks[succ].reachable) continue;
                    blocks[succ].reachable = true;
                    work.push_back(succ);
                }
            }
        };

        auto foldBinaryKnown = [&](uint8_t op, uint32_t a, uint32_t b, uint32_t& outValue) -> bool {
            switch (op) {
                case OP_ADD: outValue = a + b; return true;
                case OP_SUB: outValue = a - b; return true;
                case OP_MUL: outValue = a * b; return true;
                case OP_UDIV: outValue = b == 0u ? 0u : a / b; return true;
                case OP_SDIV: outValue = vmTruncDivS32Const(a, b); return true;
                case OP_ADDF: outValue = floatBits(bitsToFloat(a) + bitsToFloat(b)); return true;
                case OP_SUBF: outValue = floatBits(bitsToFloat(a) - bitsToFloat(b)); return true;
                case OP_MULF: outValue = floatBits(bitsToFloat(a) * bitsToFloat(b)); return true;
                case OP_DIVF: outValue = floatBits(bitsToFloat(a) / bitsToFloat(b)); return true;
                case OP_SHL: outValue = a << (b & 31u); return true;
                case OP_USHR: outValue = a >> (b & 31u); return true;
                case OP_SSHR: outValue = static_cast<uint32_t>(static_cast<int32_t>(a) >> (b & 31u)); return true;
                case OP_UMOD: outValue = b == 0u ? 0u : a % b; return true;
                case OP_SMOD: outValue = vmTruncModS32Const(a, b); return true;
                case OP_AND: outValue = a & b; return true;
                case OP_OR: outValue = a | b; return true;
                case OP_XOR: outValue = a ^ b; return true;
                default: return false;
            }
        };

        auto foldUnaryKnown = [&](uint8_t op, uint32_t value, uint32_t& outValue) -> bool {
            switch (op) {
                case OP_NOT: outValue = ~value; return true;
                case OP_UITOF: outValue = floatBits(static_cast<float>(value)); return true;
                case OP_SITOF: outValue = floatBits(static_cast<float>(static_cast<int32_t>(value))); return true;
                case OP_FTOUI: outValue = static_cast<uint32_t>(bitsToFloat(value)); return true;
                case OP_FTOSI: outValue = static_cast<uint32_t>(static_cast<int32_t>(bitsToFloat(value))); return true;
                default: return false;
            }
        };

        auto transferKnownInstruction = [&](KnownState state, size_t idx) {
            if (instrs[idx].remove) return state;
            const std::vector<uint8_t>* bytes = effectiveBytes(idx);
            const std::vector<uint8_t>& src = bytes ? *bytes : code;
            uint32_t pc = bytes ? 0u : instrs[idx].pc;
            uint8_t op = src[pc];

            RegAccess access = analyzeRegAccess(src, pc);
            for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                if (access.writes[r]) state[r] = KnownValue{};
            }

            if (op == OP_MOVI) {
                uint8_t dst = src[pc + 1];
                if (dst < VM_REG_COUNT) state[dst] = KnownValue{true, readU32BE(src, pc + 2)};
            } else if (op == OP_MOV) {
                uint8_t from = src[pc + 1];
                uint8_t to = src[pc + 2];
                if (from < VM_REG_COUNT && to < VM_REG_COUNT && state[from].known) state[to] = state[from];
            } else if (isPureBinaryOpcode(op)) {
                uint8_t a = src[pc + 1];
                uint8_t b = src[pc + 2];
                uint8_t dst = src[pc + 3];
                uint32_t folded = 0;
                if (a < VM_REG_COUNT && b < VM_REG_COUNT && dst < VM_REG_COUNT &&
                    state[a].known && state[b].known && foldBinaryKnown(op, state[a].value, state[b].value, folded)) {
                    state[dst] = KnownValue{true, folded};
                }
            } else if (isPureUnaryOpcode(op)) {
                uint8_t a = src[pc + 1];
                uint8_t dst = src[pc + 2];
                uint32_t folded = 0;
                if (a < VM_REG_COUNT && dst < VM_REG_COUNT &&
                    state[a].known && foldUnaryKnown(op, state[a].value, folded)) {
                    state[dst] = KnownValue{true, folded};
                }
            } else if (op == OP_UCMP || op == OP_SCMP || op == OP_FCMP) {
                uint8_t aReg = src[pc + 1];
                uint8_t bReg = src[pc + 2];
                if (aReg < VM_REG_COUNT && bReg < VM_REG_COUNT &&
                    state[aReg].known && state[bReg].known) {
                    uint32_t a = state[aReg].value;
                    uint32_t b = state[bReg].value;
                    bool eq = false;
                    bool gt = false;
                    bool ge = false;
                    if (op == OP_FCMP) {
                        float af = bitsToFloat(a);
                        float bf = bitsToFloat(b);
                        eq = af == bf;
                        gt = af > bf;
                        ge = af >= bf;
                    } else if (op == OP_UCMP) {
                        eq = a == b;
                        gt = a > b;
                        ge = a >= b;
                    } else {
                        int32_t as = static_cast<int32_t>(a);
                        int32_t bs = static_cast<int32_t>(b);
                        eq = as == bs;
                        gt = as > bs;
                        ge = as >= bs;
                    }
                    state[REG_EQ_FLAG] = KnownValue{true, eq ? 1u : 0u};
                    state[REG_GT_FLAG] = KnownValue{true, gt ? 1u : 0u};
                    state[REG_GE_FLAG] = KnownValue{true, ge ? 1u : 0u};
                }
            } else if (op == OP_INC || op == OP_DEC) {
                uint8_t r = src[pc + 1];
                if (r < VM_REG_COUNT && state[r].known) {
                    state[r].value += (op == OP_INC) ? 1u : static_cast<uint32_t>(-1);
                }
            }
            return state;
        };

        auto transferKnownBlock = [&](KnownState state, const VmBlockIr& block) {
            for (size_t idx : block.instrIndices) state = transferKnownInstruction(state, idx);
            return state;
        };

        bool hasIndirectJump = false;
        for (const Instr& ins : instrs) {
            if (!ins.remove && code[ins.pc] == OP_JMPI) {
                hasIndirectJump = true;
                break;
            }
        }

        std::vector<VmBlockIr> blocks = buildFunctionBlockIr();
        if (!hasIndirectJump) {
            markReachableBlocks(blocks);
            for (const VmBlockIr& block : blocks) {
                if (block.reachable) continue;
                for (size_t idx : block.instrIndices) instrs[idx].remove = true;
            }
            blocks = buildFunctionBlockIr();
        }

        std::vector<KnownState> inStates(blocks.size(), unknownState());
        std::vector<KnownState> outStates(blocks.size(), unknownState());
        bool changed = true;
        for (int iter = 0; changed && iter < 256; ++iter) {
            changed = false;
            for (size_t bi = 0; bi < blocks.size(); ++bi) {
                KnownState in = unknownState();
                bool firstPred = true;
                for (size_t pred : blocks[bi].preds) {
                    if (firstPred) {
                        in = outStates[pred];
                        firstPred = false;
                    } else {
                        in = meetKnownStates(in, outStates[pred]);
                    }
                }
                if (firstPred) in = unknownState();
                KnownState out = transferKnownBlock(in, blocks[bi]);
                if (!statesEqual(in, inStates[bi])) {
                    inStates[bi] = in;
                    changed = true;
                }
                if (!statesEqual(out, outStates[bi])) {
                    outStates[bi] = out;
                    changed = true;
                }
            }
        }

        // A bounded iteration is only an optimization budget. Never use a
        // partial fixed point as proof that a branch condition is constant.
        if (changed) std::fill(inStates.begin(), inStates.end(), unknownState());
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            KnownState state = inStates[bi];
            for (size_t idx : blocks[bi].instrIndices) {
                if (instrs[idx].remove) continue;
                uint8_t op = effectiveOp(idx);
                if ((op == OP_JMPZ || op == OP_JMPNZ) && instrs[idx].replacement.empty()) {
                    uint8_t cond = code[instrs[idx].pc + 1];
                    if (cond < VM_REG_COUNT && state[cond].known) {
                        bool taken = (op == OP_JMPZ) ? (state[cond].value == 0u) : (state[cond].value != 0u);
                        if (taken) instrs[idx].replacement = makeJumpInstruction(readU32BE(code, instrs[idx].pc + 2));
                        else instrs[idx].remove = true;
                    }
                }
                state = transferKnownInstruction(state, idx);
            }
        }

        blocks = buildFunctionBlockIr();

        std::vector<std::array<bool, VM_REG_COUNT>> use(blocks.size());
        std::vector<std::array<bool, VM_REG_COUNT>> def(blocks.size());
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            use[bi].fill(false);
            def[bi].fill(false);
            for (size_t idx : blocks[bi].instrIndices) {
                if (instrs[idx].remove) continue;
                RegAccess access = effectiveRegAccess(idx);
                for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                    if (access.reads[r] && !def[bi][r]) use[bi][r] = true;
                }
                for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                    if (access.writes[r]) def[bi][r] = true;
                }
            }
        }

        std::vector<std::array<bool, VM_REG_COUNT>> liveIn(blocks.size());
        std::vector<std::array<bool, VM_REG_COUNT>> liveOut(blocks.size());
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            liveIn[bi].fill(false);
            liveOut[bi].fill(false);
        }

        changed = true;
        // Liveness grows monotonically over a finite set of registers/blocks.
        // Dead-write removal requires convergence, even for large control flow.
        while (changed) {
            changed = false;
            for (size_t rev = blocks.size(); rev > 0; --rev) {
                size_t bi = rev - 1;
                std::array<bool, VM_REG_COUNT> outLive{};
                outLive.fill(false);
                for (size_t succ : blocks[bi].succs) {
                    for (size_t r = 0; r < VM_REG_COUNT; ++r) outLive[r] = outLive[r] || liveIn[succ][r];
                }
                std::array<bool, VM_REG_COUNT> inLive = use[bi];
                for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                    if (outLive[r] && !def[bi][r]) inLive[r] = true;
                }
                if (outLive != liveOut[bi]) {
                    liveOut[bi] = outLive;
                    changed = true;
                }
                if (inLive != liveIn[bi]) {
                    liveIn[bi] = inLive;
                    changed = true;
                }
            }
        }

        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            std::array<bool, VM_REG_COUNT> live = liveOut[bi];
            for (size_t rev = blocks[bi].instrIndices.size(); rev > 0; --rev) {
                size_t idx = blocks[bi].instrIndices[rev - 1];
                if (instrs[idx].remove || !instrs[idx].replacement.empty()) continue;
                RegAccess access = effectiveRegAccess(idx);
                if (hasOnlyDeadTemporaryWrites(access, live)) {
                    instrs[idx].remove = true;
                    continue;
                }
                applyRegAccessToLiveSet(access, live);
            }
        }

        struct CseEntry {
            uint8_t op = 0;
            uint8_t a = 0;
            uint8_t b = 0;
            uint8_t result = 0;
            bool unary = false;
        };

        auto commutativeOp = [](uint8_t op) {
            return op == OP_ADD || op == OP_MUL || op == OP_AND ||
                   op == OP_OR || op == OP_XOR;
        };

        auto cseKey = [&](uint8_t op, uint8_t a, uint8_t b, bool unary) {
            if (!unary && commutativeOp(op) && b < a) std::swap(a, b);
            return std::to_string(static_cast<int>(op)) + ":" +
                   std::to_string(static_cast<int>(a)) + ":" +
                   (unary ? "u" : std::to_string(static_cast<int>(b)));
        };

        auto entryUsesReg = [](const CseEntry& e, uint8_t r) {
            return e.result == r || e.a == r || (!e.unary && e.b == r);
        };

        for (size_t blockStart = 0; blockStart < instrs.size();) {
            size_t blockEnd = blockStart + 1;
            while (blockEnd < instrs.size()) {
                if (targets.count(instrs[blockEnd].pc) != 0) break;
                const Instr& prev = instrs[blockEnd - 1];
                if (!prev.remove && isTerminalOpcode(code[prev.pc])) break;
                ++blockEnd;
            }

            std::unordered_map<std::string, CseEntry> expressions;
            for (size_t i = blockStart; i < blockEnd; ++i) {
                if (instrs[i].remove) continue;
                uint32_t pc = instrs[i].pc;
                uint8_t op = code[pc];
                bool binary = isPureBinaryOpcode(op);
                bool unary = isPureUnaryOpcode(op);

                if (binary || unary) {
                    uint8_t a = code[pc + 1];
                    uint8_t b = unary ? 0 : code[pc + 2];
                    uint8_t dst = code[pc + (unary ? 2 : 3)];
                    std::string key = cseKey(op, a, b, unary);
                    auto found = expressions.find(key);
                    if (found != expressions.end() && found->second.result < VM_REG_COUNT &&
                        found->second.result != dst) {
                        instrs[i].replacement = makeMovInstruction(found->second.result, dst);
                    }
                }

                RegAccess access = analyzeRegAccess(code, pc);
                for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                    if (!access.writes[r]) continue;
                    uint8_t written = static_cast<uint8_t>(r);
                    for (auto it = expressions.begin(); it != expressions.end();) {
                        if (entryUsesReg(it->second, written)) it = expressions.erase(it);
                        else ++it;
                    }
                }

                if (binary || unary) {
                    uint8_t a = code[pc + 1];
                    uint8_t b = unary ? 0 : code[pc + 2];
                    uint8_t dst = code[pc + (unary ? 2 : 3)];
                    // The key describes input values BEFORE the instruction. If
                    // dst aliases an input, that key no longer names those values.
                    if (dst != a && (unary || dst != b)) {
                        expressions[cseKey(op, a, b, unary)] = CseEntry{op, a, b, dst, unary};
                    }
                }
            }

            blockStart = blockEnd;
        }

        struct LoadEntry {
            uint8_t result = 0;
            bool indirect = false;
            uint8_t addrReg = 0;
            uint32_t addr = 0;
        };

        auto loadEntryUsesReg = [](const LoadEntry& e, uint8_t r) {
            return e.result == r || (e.indirect && e.addrReg == r);
        };

        for (size_t blockStart = 0; blockStart < instrs.size();) {
            size_t blockEnd = blockStart + 1;
            while (blockEnd < instrs.size()) {
                if (targets.count(instrs[blockEnd].pc) != 0) break;
                const Instr& prev = instrs[blockEnd - 1];
                if (!prev.remove && isTerminalOpcode(code[prev.pc])) break;
                ++blockEnd;
            }

            std::unordered_map<std::string, LoadEntry> loads;
            for (size_t i = blockStart; i < blockEnd; ++i) {
                if (instrs[i].remove) continue;
                uint32_t pc = instrs[i].pc;
                uint8_t op = code[pc];

                if (op == OP_LOAD) {
                    uint8_t dst = code[pc + 1];
                    uint32_t addr = readU32BE(code, pc + 2);
                    std::string key = "L:" + std::to_string(addr);
                    auto found = loads.find(key);
                    if (found != loads.end() && found->second.result != dst) {
                        instrs[i].replacement = makeMovInstruction(found->second.result, dst);
                    }
                } else if (op == OP_LOADI) {
                    uint8_t dst = code[pc + 1];
                    uint8_t addrReg = code[pc + 2];
                    std::string key = "I:" + std::to_string(static_cast<int>(addrReg));
                    auto found = loads.find(key);
                    if (found != loads.end() && found->second.result != dst) {
                        instrs[i].replacement = makeMovInstruction(found->second.result, dst);
                    }
                }

                if (op == OP_STORE || op == OP_STOREI || op == OP_CALL || op == OP_FILE_RD || op == OP_DIR_ENTRY) {
                    loads.clear();
                }

                RegAccess access = analyzeRegAccess(code, pc);
                for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                    if (!access.writes[r]) continue;
                    uint8_t written = static_cast<uint8_t>(r);
                    for (auto it = loads.begin(); it != loads.end();) {
                        if (loadEntryUsesReg(it->second, written)) it = loads.erase(it);
                        else ++it;
                    }
                }

                if (op == OP_LOAD) {
                    uint8_t dst = code[pc + 1];
                    uint32_t addr = readU32BE(code, pc + 2);
                    loads["L:" + std::to_string(addr)] = LoadEntry{dst, false, 0, addr};
                } else if (op == OP_LOADI) {
                    uint8_t dst = code[pc + 1];
                    uint8_t addrReg = code[pc + 2];
                    if (dst != addrReg) {
                        loads["I:" + std::to_string(static_cast<int>(addrReg))] = LoadEntry{dst, true, addrReg, 0};
                    }
                }
            }

            blockStart = blockEnd;
        }
    }

    if (optimizationLevel >= 2) {
    bool unreachable = false;
    for (size_t i = 0; i < instrs.size(); ++i) {
        const Instr& ins = instrs[i];
        if (targets.count(ins.pc) != 0) unreachable = false;
        if (instrs[i].remove) continue;
        if (unreachable) {
            instrs[i].remove = true;
            continue;
        }
        if (isTerminalOpcode(code[ins.pc])) unreachable = true;
    }

    for (size_t blockStart = 0; blockStart < instrs.size();) {
        size_t blockEnd = blockStart + 1;
        while (blockEnd < instrs.size()) {
            if (targets.count(instrs[blockEnd].pc) != 0) break;
            const Instr& prev = instrs[blockEnd - 1];
            if (!prev.remove && isTerminalOpcode(code[prev.pc])) break;
            ++blockEnd;
        }

        std::array<bool, VM_REG_COUNT> live{};
        live.fill(true);
        for (size_t k = blockEnd; k > blockStart; --k) {
            size_t i = k - 1;
            if (instrs[i].remove) continue;
            RegAccess access = analyzeRegAccess(code, instrs[i].pc);
            if (hasOnlyDeadTemporaryWrites(access, live)) {
                instrs[i].remove = true;
                continue;
            }
            applyRegAccessToLiveSet(access, live);
        }

        blockStart = blockEnd;
    }
    }

    if (optimizationLevel >= 2) {
    struct KnownReg {
        bool known = false;
        uint32_t value = 0;
    };

    for (size_t blockStart = 0; blockStart < instrs.size();) {
        size_t blockEnd = blockStart + 1;
        while (blockEnd < instrs.size()) {
            if (targets.count(instrs[blockEnd].pc) != 0) break;
            const Instr& prev = instrs[blockEnd - 1];
            if (!prev.remove && isTerminalOpcode(code[prev.pc])) break;
            ++blockEnd;
        }

        std::array<KnownReg, VM_REG_COUNT> knownRegs{};
        for (size_t i = blockStart; i < blockEnd; ++i) {
            if (instrs[i].remove) continue;
            uint32_t pc = instrs[i].pc;
            uint8_t op = code[pc];
            if (op == OP_MOVI) {
                uint8_t dst = code[pc + 1];
                uint32_t value = readU32BE(code, pc + 2);
                if (dst < VM_REG_COUNT && targets.count(pc) == 0 &&
                    knownRegs[dst].known && knownRegs[dst].value == value) {
                    instrs[i].remove = true;
                    continue;
                }
            }

            RegAccess access = analyzeRegAccess(code, pc);
            std::array<KnownReg, VM_REG_COUNT> before = knownRegs;
            for (size_t r = 0; r < VM_REG_COUNT; ++r) {
                if (access.writes[r]) knownRegs[r] = KnownReg{};
            }

            if (op == OP_MOVI) {
                uint8_t dst = code[pc + 1];
                if (dst < VM_REG_COUNT) knownRegs[dst] = KnownReg{true, readU32BE(code, pc + 2)};
            } else if (op == OP_MOV) {
                uint8_t src = code[pc + 1];
                uint8_t dst = code[pc + 2];
                if (src < VM_REG_COUNT && dst < VM_REG_COUNT && before[src].known) {
                    knownRegs[dst] = before[src];
                }
            }
        }

        blockStart = blockEnd;
    }
    }

    std::unordered_map<uint32_t, std::vector<uint8_t>> insertBefore;
    std::set<size_t> hoistedInstrs;

    if (optimizationLevel >= 3) {
    auto canHoistMovI = [&](size_t startIdx, size_t movIdx, size_t endIdx) -> bool {
        if (hoistedInstrs.count(movIdx) || instrs[movIdx].remove) return false;
        uint32_t pc = instrs[movIdx].pc;
        if (code[pc] != OP_MOVI || targets.count(pc) != 0) return false;
        uint8_t dst = code[pc + 1];
        if (!isTemporaryRegister(dst)) return false;

        for (size_t k = startIdx; k < movIdx; ++k) {
            if (instrs[k].remove) continue;
            RegAccess access = analyzeRegAccess(code, instrs[k].pc);
            if (access.reads[dst] || access.writes[dst]) return false;
        }
        for (size_t k = movIdx + 1; k <= endIdx; ++k) {
            if (instrs[k].remove) continue;
            RegAccess access = analyzeRegAccess(code, instrs[k].pc);
            if (access.writes[dst]) return false;
        }
        return true;
    };

    for (size_t endIdx = 0; endIdx < instrs.size(); ++endIdx) {
        if (instrs[endIdx].remove) continue;
        uint8_t op = code[instrs[endIdx].pc];
        if (op != OP_JMP && op != OP_JMPZ && op != OP_JMPNZ) continue;
        uint32_t target = resolveJumpTarget(branchTargetFor(instrs[endIdx]));
        if (target >= instrs[endIdx].pc) continue;
        auto startIt = instrByPc.find(target);
        if (startIt == instrByPc.end()) continue;
        size_t startIdx = startIt->second;
        if (callTargets.count(target) != 0) continue;
        if (startIdx == 0) continue;
        const Instr& prev = instrs[startIdx - 1];
        if (prev.pc + prev.len != target) continue;
        bool hasForwardEntry = false;
        auto incomingIt = incomingBranches.find(target);
        if (incomingIt != incomingBranches.end()) {
            for (uint32_t fromPc : incomingIt->second) {
                if (fromPc < target) {
                    hasForwardEntry = true;
                    break;
                }
            }
        }
        if (hasForwardEntry) continue;
        for (size_t i = startIdx; i <= endIdx; ++i) {
            if (!canHoistMovI(startIdx, i, endIdx)) continue;
            uint32_t pc = instrs[i].pc;
            std::vector<uint8_t>& bytes = insertBefore[target];
            bytes.insert(bytes.end(), code.begin() + pc, code.begin() + pc + instrs[i].len);
            instrs[i].remove = true;
            hoistedInstrs.insert(i);
        }
    }
    }

    std::vector<uint32_t> oldToNew(code.size() + 1, 0);
    std::vector<uint8_t> out;
    out.reserve(code.size());
    for (const Instr& ins : instrs) {
        auto inserted = insertBefore.find(ins.pc);
        if (inserted != insertBefore.end()) {
            out.insert(out.end(), inserted->second.begin(), inserted->second.end());
        }
        uint32_t newPc = static_cast<uint32_t>(out.size());
        for (uint32_t p = ins.pc; p < ins.pc + ins.len; ++p) oldToNew[p] = newPc;
        if (!ins.remove) {
            if (!ins.replacement.empty()) {
                out.insert(out.end(), ins.replacement.begin(), ins.replacement.end());
            } else {
                out.insert(out.end(), code.begin() + ins.pc, code.begin() + ins.pc + ins.len);
            }
        }
    }
    oldToNew[code.size()] = static_cast<uint32_t>(out.size());

    auto mapTarget = [&](uint32_t oldTarget) -> uint32_t {
        if (oldTarget > code.size()) throw CompileError("internal optimizer target remap out of range");
        return oldToNew[oldTarget];
    };

    for (const Instr& ins : instrs) {
        if (ins.remove) continue;
        uint32_t newPc = oldToNew[ins.pc];
        uint8_t originalOp = code[ins.pc];
        uint8_t op = out[newPc];
        if (originalOp == OP_JMP || originalOp == OP_CALL) {
            uint32_t target = readU32BE(code, ins.pc + 1);
            if (originalOp == OP_JMP) target = resolveJumpTarget(target);
            writeU32BE(out, newPc + 1, mapTarget(target));
        } else if (originalOp == OP_JMPZ || originalOp == OP_JMPNZ) {
            uint32_t target = mapTarget(resolveJumpTarget(readU32BE(code, ins.pc + 2)));
            if (op == OP_JMP) writeU32BE(out, newPc + 1, target);
            else writeU32BE(out, newPc + 2, target);
        }
    }

    if (out.size() < code.size()) return optimizeBytecode(out, optimizationLevel);
    return out;
}

// ----------------------------- compiler/parser -----------------------------

struct VarInfo {
    int32_t frameOffset = 0;
    uint32_t globalAddr = 0;
    uint8_t byteOffset = 0;
    uint32_t length = 1;
    bool isArray = false;
    bool isGlobal = false;
    bool hasStorage = true;
    bool hasKnownLength = true;
    bool compactScalar = false;
    bool wordReserved = false;
    CType type = makeType(TypeKind::Int);
};

struct FieldInfo {
    std::string name;
    CType type = makeType(TypeKind::Int);
    uint32_t offset = 0;
    uint8_t byteOffset = 0;
    uint32_t length = 1;
    bool isArray = false;
    bool compactScalar = false;
    bool wordReserved = false;
    bool isBitField = false;
    uint8_t bitOffset = 0;
    uint8_t bitWidth = 0;
};

struct AggregateInfo {
    bool isUnion = false;
    uint32_t size = 0;
    std::vector<FieldInfo> fields;
    std::unordered_map<std::string, size_t> fieldByName;
};

enum class AddressMode { Word, WordSmall, PackedWord0, PackedIndex, ByteArray, BitField };

struct LValue {
    int addrReg = -1;
    CType type = makeType(TypeKind::Int);
    bool isArray = false;
    uint32_t length = 1;
    AddressMode mode = AddressMode::Word;
    bool hasAbsoluteAddr = false;
    uint32_t absoluteAddr = 0;
    uint8_t bitOffset = 0;
    uint8_t bitWidth = 0;
};

struct Expr {
    int reg = -1;
    int regHi = -1;
    CType type = makeType(TypeKind::Int);
    bool isLValue = false;
    LValue lvalue;
    bool isConst = false;
    uint32_t constValue = 0;
    uint32_t constHigh = 0;
    std::string constLabel;

    Expr() = default;
    Expr(int r, const CType& t) : reg(r), type(t) {}
    Expr(int low, int high, const CType& t) : reg(low), regHi(high), type(t) {}
};

enum class HirExprKind { Const, Var, Unary, Binary, Compare, Cast };
enum class HirUnaryOp { Neg, BitNot, LogicalNot, SinF, CosF };
enum class HirBinaryOp {
    Add, Sub, Mul, Div, Mod,
    BitAnd, BitOr, BitXor,
    Shl, Shr,
    LogicalAnd, LogicalOr
};

struct HirExpr {
    HirExprKind kind = HirExprKind::Const;
    CType type = makeType(TypeKind::Int);
    uint32_t constValue = 0;
    std::string name;
    HirUnaryOp unaryOp = HirUnaryOp::Neg;
    HirBinaryOp binaryOp = HirBinaryOp::Add;
    CmpOp cmpOp = CMP_EQ;
    std::shared_ptr<HirExpr> lhs;
    std::shared_ptr<HirExpr> rhs;
};

using HirExprPtr = std::shared_ptr<HirExpr>;

struct ParamInfo {
    CType type = makeType(TypeKind::Int);
    std::string name;
};

struct FunctionInfo {
    std::string label;
    std::vector<std::string> paramNames;
    std::vector<CType> paramTypes;
    CType returnType = makeType(TypeKind::Int);
    uint32_t frameSize = 0;
    bool defined = false;
    bool signatureKnown = false;
    bool isVariadic = false;
    bool inlineCandidate = false;
    size_t inlineExprStart = 0;
    size_t inlineExprEnd = 0;
};

struct GlobalInit {
    std::string name;
    uint32_t addr = 0;
    uint32_t slots = 0;
    std::vector<uint32_t> words;
    std::map<uint32_t, std::string> labelWords;
};

struct SwitchCaseInfo {
    uint32_t value = 0;
    std::string label;
};

struct SwitchContext {
    CType compareType = makeType(TypeKind::Int);
    std::vector<SwitchCaseInfo> cases;
    std::unordered_map<uint32_t, std::string> labelByValue;
    bool hasDefault = false;
    std::string defaultLabel;
    std::string endLabel;
};

struct CallSiteInfo {
    std::string caller;
    std::string callee;
    uint32_t transientWords = 0;
};

struct InlineArg {
    Expr value;
};

struct SdArrayBuffer {
    Expr base;
    uint32_t length = 0;
};

enum class InlineAsmFieldKind { Reg, Imm16, Imm32 };

struct InlineAsmInstrSpec {
    Opcode op = OP_HALT;
    std::vector<InlineAsmFieldKind> fields;
    bool appendTerrainScratchRegs = false;
};

static std::string asciiUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

static std::string trimAscii(const std::string& s) {
    size_t first = 0;
    while (first < s.size() && std::isspace(static_cast<unsigned char>(s[first]))) first++;
    size_t last = s.size();
    while (last > first && std::isspace(static_cast<unsigned char>(s[last - 1]))) last--;
    return s.substr(first, last - first);
}

static bool parseUnsignedAutoBase(const std::string& text, uint32_t& out) {
    if (text.empty()) return false;
    size_t pos = 0;
    int base = 10;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        pos = 2;
        base = 16;
    } else if (text.size() > 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B')) {
        pos = 2;
        base = 2;
    }
    if (pos >= text.size()) return false;
    uint64_t value = 0;
    for (; pos < text.size(); ++pos) {
        char c = text[pos];
        int digit = -1;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return false;
        if (digit < 0 || digit >= base) return false;
        value = value * static_cast<uint32_t>(base) + static_cast<uint32_t>(digit);
        if (value > std::numeric_limits<uint32_t>::max()) return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

static bool parseAsmIntegerToken(std::string text, uint32_t& out) {
    if (text.empty()) return false;
    if (text[0] == '#') text.erase(text.begin());
    if (text.empty()) return false;
    bool negative = false;
    if (text[0] == '+' || text[0] == '-') {
        negative = text[0] == '-';
        text.erase(text.begin());
    }
    uint32_t magnitude = 0;
    if (!parseUnsignedAutoBase(text, magnitude)) return false;
    out = negative ? static_cast<uint32_t>(0u - magnitude) : magnitude;
    return true;
}

static int parseAsmRegisterName(const std::string& text) {
    std::string u = asciiUpper(text);
    if (u == "SP") return REG_SP;
    if (u == "FP") return REG_FP;
    if (u == "EQ" || u == "EQ_FLAG") return REG_EQ_FLAG;
    if (u == "GT" || u == "GT_FLAG") return REG_GT_FLAG;
    if (u == "GE" || u == "GE_FLAG") return REG_GE_FLAG;
    if (u.rfind("REG_", 0) == 0) u = u.substr(4);
    if (u == "SP") return REG_SP;
    if (u == "FP") return REG_FP;
    if (u.size() >= 2 && u[0] == 'R') {
        uint32_t reg = 0;
        if (parseUnsignedAutoBase(u.substr(1), reg) && reg <= REG_FP) return static_cast<int>(reg);
    }
    return -1;
}

static const std::unordered_map<std::string, InlineAsmInstrSpec>& inlineAsmInstrSpecs() {
    static const std::unordered_map<std::string, InlineAsmInstrSpec> specs = [] {
        using K = InlineAsmFieldKind;
        std::unordered_map<std::string, InlineAsmInstrSpec> m;
        auto add = [&](const std::string& name, Opcode op, std::initializer_list<K> fields, bool terrainTail = false) {
            m[name] = InlineAsmInstrSpec{op, std::vector<K>(fields), terrainTail};
            m["OP_" + name] = m[name];
        };
        auto regs = [&](size_t count) {
            std::vector<K> v(count, K::Reg);
            return v;
        };
        auto addRegs = [&](const std::string& name, Opcode op, size_t count, bool terrainTail = false) {
            InlineAsmInstrSpec spec;
            spec.op = op;
            spec.fields = regs(count);
            spec.appendTerrainScratchRegs = terrainTail;
            m[name] = spec;
            m["OP_" + name] = spec;
        };

        add("STORE", OP_STORE, {K::Reg, K::Imm32});
        add("LOAD", OP_LOAD, {K::Reg, K::Imm32});
        addRegs("MOV", OP_MOV, 2);
        add("MOVI", OP_MOVI, {K::Reg, K::Imm32});
        addRegs("ADD", OP_ADD, 3);
        addRegs("SUB", OP_SUB, 3);
        addRegs("MUL", OP_MUL, 3);
        addRegs("UDIV", OP_UDIV, 3);
        addRegs("UCMP", OP_UCMP, 2);
        add("JMP", OP_JMP, {K::Imm32});
        add("JMPZ", OP_JMPZ, {K::Reg, K::Imm32});
        add("JMPNZ", OP_JMPNZ, {K::Reg, K::Imm32});
        addRegs("DRWBUFF", OP_DRWBUFF, 0);
        addRegs("PUTPXL", OP_PUTPXL, 2);
        addRegs("KBRX1", OP_KBRX1, 3);
        addRegs("HALT", OP_HALT, 0);
        addRegs("DRWLN", OP_DRWLN, 5);
        addRegs("CLRBUFF", OP_CLRBUFF, 1);
        addRegs("FILLTRI", OP_FILLTRI, 7);
        addRegs("LOADI", OP_LOADI, 2);
        addRegs("STOREI", OP_STOREI, 2);
        addRegs("JMPI", OP_JMPI, 1);
        addRegs("INC", OP_INC, 1);
        addRegs("DEC", OP_DEC, 1);
        addRegs("MOVMS", OP_MOVMS, 1);
        addRegs("GPIOMODE", OP_GPIOMODE, 2);
        addRegs("GPIOSET", OP_GPIOSET, 2);
        addRegs("PUSH", OP_PUSH, 1);
        addRegs("POP", OP_POP, 1);
        add("CALL", OP_CALL, {K::Imm32});
        addRegs("RET", OP_RET, 0);
        addRegs("MOVRNDI", OP_MOVRNDI, 1);
        addRegs("SDIV", OP_SDIV, 3);
        addRegs("ADDF", OP_ADDF, 3);
        addRegs("SUBF", OP_SUBF, 3);
        addRegs("MULF", OP_MULF, 3);
        addRegs("DIVF", OP_DIVF, 3);
        addRegs("SCMP", OP_SCMP, 2);
        addRegs("FCMP", OP_FCMP, 2);
        addRegs("SHL", OP_SHL, 3);
        addRegs("USHR", OP_USHR, 3);
        addRegs("SSHR", OP_SSHR, 3);
        addRegs("UMOD", OP_UMOD, 3);
        addRegs("SMOD", OP_SMOD, 3);
        addRegs("AND", OP_AND, 3);
        addRegs("OR", OP_OR, 3);
        addRegs("XOR", OP_XOR, 3);
        addRegs("NOT", OP_NOT, 2);
        addRegs("UITOF", OP_UITOF, 2);
        addRegs("SITOF", OP_SITOF, 2);
        addRegs("FTOUI", OP_FTOUI, 2);
        addRegs("FTOSI", OP_FTOSI, 2);
        add("ENTER", OP_ENTER, {K::Imm16});
        addRegs("LEAVE", OP_LEAVE, 0);
        addRegs("SINF", OP_SINF, 2);
        addRegs("COSF", OP_COSF, 2);
        addRegs("FILLTRI_GOURAUD", OP_FILLTRI_GOURAUD, 12);
        addRegs("FILLTRI3D_Z", OP_FILLTRI3D_Z, 11);
        addRegs("FILLQUAD3D_Z", OP_FILLQUAD3D_Z, 14);
        addRegs("MOV_RENDER_STAT", OP_MOV_RENDER_STAT, 2);
        addRegs("SET_RENDER_STATS", OP_SET_RENDER_STATS, 1);
        addRegs("FILLQUAD3D_GOURAUD_Z", OP_FILLQUAD3D_GOURAUD_Z, 17);
        addRegs("FILLTRI3D_GOURAUD_Z", OP_FILLTRI3D_GOURAUD_Z, 13);
        addRegs("FILLTRI3D_TEX_Z", OP_FILLTRI3D_TEX_Z, 20);
        addRegs("FILLQUAD3D_TEX_Z", OP_FILLQUAD3D_TEX_Z, 25);
        addRegs("FILLQUAD3D_TEX_Z_TILED", OP_FILLQUAD3D_TEX_Z_TILED, 25);
        addRegs("FILLTRI3D_TEX_Z_MASK", OP_FILLTRI3D_TEX_Z_MASK, 21);
        addRegs("FILLQUAD3D_TEX_Z_MASK", OP_FILLQUAD3D_TEX_Z_MASK, 26);
        addRegs("FILE_EXIST", OP_FILE_EXIST, 4);
        addRegs("FILE_DEL", OP_FILE_DEL, 4);
        addRegs("FILE_MAKE", OP_FILE_MAKE, 4);
        addRegs("FILE_SIZE", OP_FILE_SIZE, 4);
        addRegs("FILE_RD", OP_FILE_RD, 7);
        addRegs("FILE_WR", OP_FILE_WR, 7);
        addRegs("DIR_MAKE", OP_DIR_MAKE, 4);
        addRegs("DIR_DEL", OP_DIR_DEL, 4);
        addRegs("DIR_ENTRY", OP_DIR_ENTRY, 9);
        addRegs("FILLRECT2D", OP_FILLRECT2D, 5);
        addRegs("FILLRECT2D_TEX", OP_FILLRECT2D_TEX, 5);
        addRegs("FILLRECT2D_TEX_MASKING", OP_FILLRECT2D_TEX_MASKING, 6);
        addRegs("PUTFONT", OP_PUTFONT, 6);
        addRegs("VGA4_PRESENT", OP_VGA4_PRESENT, 0);
        addRegs("VGA4_CLEAR", OP_VGA4_CLEAR, 1);
        addRegs("VGA4_PUTPXL", OP_VGA4_PUTPXL, 3);
        addRegs("VGA4_FILLRECT", OP_VGA4_FILLRECT, 5);
        addRegs("VGA4_DRWLN", OP_VGA4_DRWLN, 5);
        addRegs("VGA4_PUTGLYPH", OP_VGA4_PUTGLYPH, 6);
        addRegs("RUNPROG", OP_RUNPROG, 3);
        addRegs("FILL_PACKED_TERRAIN_MESH_LIST", OP_FILL_PACKED_TERRAIN_MESH_LIST, 10, true);
        addRegs("SDMOUNT", OP_SDMOUNT, 1);

        m["PRESENT"] = m["DRWBUFF"];
        m["DRAWBUFFER"] = m["DRWBUFF"];
        m["CLEARBUFFER"] = m["CLRBUFF"];
        m["DRWVGA4"] = m["VGA4_PRESENT"];
        m["PUTFONT_HALFRES"] = m["PUTFONT"];
        m["PUTFONT_VGA4"] = m["VGA4_PUTGLYPH"];
        return m;
    }();
    return specs;
}

struct InlineAsmCOperand {
    std::string constraint;
    bool output = false;
    bool readWrite = false;
    bool immediate = false;
    bool hasImmediateValue = false;
    uint32_t immediateValue = 0;
    int reg = -1;
    CType type = makeType(TypeKind::UInt);
    LValue lvalue;
    bool hasLValue = false;
};

struct InlineAsmTemplateOperand {
    enum class Kind { Placeholder, Register, Immediate, Label } kind = Kind::Immediate;
    int index = -1;
    int reg = -1;
    uint32_t immediate = 0;
    std::string label;
    std::string original;
};

struct FrameRange {
    uint32_t offset = 0;
    uint32_t slots = 0;
};

struct SavedExpr {
    Expr value;
    uint32_t lowSlot = std::numeric_limits<uint32_t>::max();
    uint32_t highSlot = std::numeric_limits<uint32_t>::max();
    uint32_t addressSlot = std::numeric_limits<uint32_t>::max();
};

struct LocalScope {
    std::unordered_map<std::string, VarInfo> vars;
    std::vector<FrameRange> ownedFrameRanges;
    uint32_t packedFrameOffset = 0;
    uint8_t packedBytesUsed = 4;
};

class Parser {
public:
    Parser(std::vector<Token> toks, uint32_t varBase, uint32_t stackReserveWords, int optimizationLevel)
        : toks_(std::move(toks)),
          stackBase_(varBase),
          stackReserveWords_(stackReserveWords),
          useStackReserve_(stackReserveWords != 0),
          optimizationLevel_(optimizationLevel) {}

    std::vector<uint8_t> compile() {
        out_.emitMovI(REG_SP, stackBase_);
        out_.emitMovI(REG_FP, stackBase_);
        out_.emitJmp(".program_start");

        collectFunctionSignatures();
        collectGlobalDeclarations();

        while (!isEnd()) {
            if (cur().text == "typedef") parseTypedefDeclaration();
            else if (isAggregateDefinitionAhead()) skipAggregateDefinitionForSignatureScan();
            else if (isEnumDefinitionAhead()) skipEnumDefinitionForSignatureScan();
            else if (isAggregateForwardDeclarationAhead()) parseAggregateForwardDeclaration();
            else if (isFunctionDeclarationAhead()) parseFunctionOrPrototype();
            else if (isGlobalDeclarationAhead()) recordVisibleGlobalDeclaration();
            else parseFunction();
        }

        auto it = functions_.find("main");
        if (it == functions_.end() || !it->second.defined) {
            error(cur(), "missing main() function");
        }
        if (isAggregate(it->second.returnType)) {
            error(cur(), "main cannot return a struct or union on this VM target");
        }
        if (nextGlobalAddr_ > stackBase_) {
            std::ostringstream ss;
            ss << "global storage uses " << nextGlobalAddr_
               << " VM words, which overlaps initial SP " << stackBase_
               << "; pass a larger --var-base";
            throw CompileError(ss.str());
        }
        requiredMemoryWords_ = calculateRequiredMemoryWords();
        out_.markLabel(".program_start");
        emitGlobalInitializers();
        out_.emitCall(functionLabel("main"));
        out_.emitHalt();
        out_.patchAll();
        if (optimizationLevel_ > 0 && !hasVolatileObject_ && !hasIndirectCall_ &&
            !hasInlineOptimizationBarrier_) {
            if (optimizationLevel_ >= 3) {
                std::vector<uint8_t> o2 = optimizeBytecode(out_.code, 2);
                std::vector<uint8_t> o3 = optimizeBytecode(o2, 3);
                out_.code = (o3.size() <= o2.size()) ? std::move(o3) : std::move(o2);
            } else {
                out_.code = optimizeBytecode(out_.code, optimizationLevel_);
            }
        }
        return out_.code;
    }

    uint32_t requiredMemoryWords() const { return requiredMemoryWords_; }

private:
    std::vector<Token> toks_;
    size_t pos_ = 0;
    ByteEmitter out_;
    uint32_t stackBase_ = 0;
    uint32_t stackReserveWords_ = 0;
    bool useStackReserve_ = false;
    int optimizationLevel_ = 3;
    bool hasIndirectCall_ = false;
    bool hasInlineOptimizationBarrier_ = false;
    uint32_t requiredMemoryWords_ = 0;
    // Word zero is reserved so a null pointer never designates a C object.
    uint32_t nextGlobalAddr_ = 1;
    uint32_t packedGlobalAddr_ = 0;
    uint8_t packedGlobalBytesUsed_ = 4;
    uint32_t nextFrameOffset_ = 1;
    uint32_t currentFrameSize_ = 0;
    uint32_t currentFrameSizePatch_ = 0;
    int labelCounter_ = 0;
    std::string currentFunction_;
    CType currentReturnType_ = makeType(TypeKind::Void);
    bool currentHasHiddenReturn_ = false;
    int32_t currentHiddenReturnOffset_ = 0;
    std::vector<LocalScope> localScopes_;
    std::vector<FrameRange> freeFrameRanges_;
    std::unordered_map<std::string, VarInfo> globals_;
    std::unordered_map<std::string, FunctionInfo> functions_;
    std::unordered_map<std::string, AggregateInfo> aggregates_;
    std::unordered_map<std::string, Expr> enumConstants_;
    std::unordered_set<std::string> enumTags_;
    std::unordered_map<std::string, CType> typedefs_;
    std::unordered_map<std::string, std::string> stringLiteralGlobals_;
    std::unordered_map<std::string, Token> globalDeclTokens_;
    std::unordered_set<std::string> visibleGlobals_;
    std::vector<GlobalInit> globalInits_;
    std::vector<CallSiteInfo> callSites_;
    std::vector<std::unordered_map<std::string, InlineArg>> inlineArgScopes_;
    int hirParseDepth_ = 0;
    bool tempUsed_[32] = {};
    std::vector<std::string> breakLabels_;
    std::vector<std::string> continueLabels_;
    std::vector<SwitchContext> switchContexts_;
    uint32_t staticLocalCounter_ = 0;
    uint32_t stringLiteralCounter_ = 0;
    bool hasVolatileObject_ = false;

    // ----- token helpers -----
    const Token& cur(int off = 0) const {
        size_t p = pos_ + static_cast<size_t>(off);
        if (p >= toks_.size()) return toks_.back();
        return toks_[p];
    }

    bool isEnd() const { return cur().kind == TokKind::End; }

    bool match(const std::string& s) {
        if (cur().text == s) { pos_++; return true; }
        return false;
    }

    void expect(const std::string& s) {
        if (!match(s)) error(cur(), "expected '" + s + "', got '" + cur().text + "'");
    }

    std::string expectIdent() {
        if (cur().kind != TokKind::Ident) error(cur(), "expected identifier, got '" + cur().text + "'");
        std::string s = cur().text;
        pos_++;
        return s;
    }

    uint32_t expectNumberU32() {
        if (cur().kind != TokKind::Number || cur().numKind == NumKind::Float || cur().numKind == NumKind::Double) error(cur(), "expected integer literal, got '" + cur().text + "'");
        if (cur().u64value > std::numeric_limits<uint32_t>::max()) error(cur(), "integer literal is too large for this field");
        uint32_t v = cur().uvalue;
        pos_++;
        return v;
    }

    uint8_t expectU8Literal(const char* what) {
        uint32_t v = expectNumberU32();
        if (v > 255) {
            std::ostringstream ss;
            ss << what << " must be an integer literal from 0 to 255";
            throw CompileError(ss.str());
        }
        return static_cast<uint8_t>(v);
    }

    bool isTypeToken(const Token& t) const {
        return t.text == "const" || t.text == "volatile" ||
               t.text == "int" || t.text == "uint" || t.text == "int8" || t.text == "uint8" ||
               t.text == "int16" || t.text == "uint16" || t.text == "bool" || t.text == "_Bool" || t.text == "char" ||
               t.text == "int64" || t.text == "uint64" ||
               t.text == "signed" || t.text == "unsigned" || t.text == "short" ||
               t.text == "long" || t.text == "double" ||
               t.text == "float" || t.text == "void" ||
               t.text == "struct" || t.text == "union" || t.text == "enum" ||
               (t.kind == TokKind::Ident && typedefs_.count(t.text) != 0);
    }

    bool isDeclarationStart(const Token& t) const {
        return t.text == "__vmcc_word" || t.text == "static" || isTypeToken(t);
    }

    size_t skipTypeAhead(size_t p) const {
        while (p < toks_.size() && (toks_[p].text == "const" || toks_[p].text == "volatile")) p++;
        if (p >= toks_.size() || !isTypeToken(toks_[p])) return p;
        if (toks_[p].kind == TokKind::Ident && typedefs_.count(toks_[p].text)) {
            p++;
        } else if (toks_[p].text == "struct" || toks_[p].text == "union" || toks_[p].text == "enum") {
            if (p + 1 >= toks_.size() || toks_[p + 1].kind != TokKind::Ident) return p;
            p += 2;
        } else {
            bool sawBuiltin = false;
            bool sawSignedness = false;
            bool sawShort = false;
            int longCount = 0;
            bool sawInt = false;
            bool sawChar = false;
            for (;;) {
                if (p >= toks_.size()) break;
                const std::string& s = toks_[p].text;
                if (s == "int") {
                    if (sawBuiltin || sawInt || sawChar) break;
                    sawInt = true;
                    p++;
                    continue;
                }
                if (s == "uint" || s == "int8" || s == "uint8" ||
                    s == "int16" || s == "uint16" || s == "int64" || s == "uint64" ||
                    s == "bool" || s == "_Bool" || s == "float" || s == "void" || s == "double") {
                    if (sawBuiltin || sawShort || longCount > 0 || sawChar || sawSignedness || sawInt) break;
                    sawBuiltin = true;
                    p++;
                    continue;
                }
                if (s == "signed" || s == "unsigned") {
                    if (sawSignedness || sawBuiltin || sawInt) break;
                    sawSignedness = true;
                    p++;
                    continue;
                }
                if (s == "short") {
                    if (sawShort || longCount > 0 || sawBuiltin || sawChar) break;
                    sawShort = true;
                    p++;
                    continue;
                }
                if (s == "long") {
                    if (sawShort || sawBuiltin || sawChar || longCount >= 2) break;
                    longCount++;
                    p++;
                    continue;
                }
                if (s == "char") {
                    if (sawChar || sawBuiltin || sawShort || longCount > 0 || sawInt) break;
                    sawChar = true;
                    p++;
                    continue;
                }
                break;
            }
            if (!sawBuiltin && !sawSignedness && !sawShort && longCount == 0 && !sawChar && !sawInt) return p;
        }
        while (p < toks_.size() && (toks_[p].text == "const" || toks_[p].text == "volatile")) p++;
        while (p < toks_.size() && toks_[p].text == "*") {
            p++;
            while (p < toks_.size() && (toks_[p].text == "const" || toks_[p].text == "volatile")) p++;
        }
        return p;
    }

    bool isAggregateDefinitionAhead() const {
        return (cur().text == "struct" || cur().text == "union") &&
               cur(1).kind == TokKind::Ident &&
               cur(2).text == "{";
    }

    bool isAggregateForwardDeclarationAhead() const {
        return (cur().text == "struct" || cur().text == "union") &&
               cur(1).kind == TokKind::Ident && cur(2).text == ";";
    }

    bool isEnumDefinitionAhead() const {
        return cur().text == "enum" &&
               (cur(1).text == "{" || (cur(1).kind == TokKind::Ident && cur(2).text == "{"));
    }

    void skipEnumDefinitionForSignatureScan() {
        expect("enum");
        if (cur().kind == TokKind::Ident) pos_++;
        skipBalancedTokenBlock("{", "}");
        expect(";");
    }

    void parseAggregateForwardDeclaration() {
        pos_ += 2;
        expect(";");
    }

    void parseTypedefDeclaration() {
        expect("typedef");
        CType baseType = parseType(false);
        for (;;) {
            CType type = baseType;
            Token nameToken = cur();
            std::string name;
            if (cur().text == "(" && cur(1).text == "*") {
                ParenthesizedPointerDeclarator declarator = parseParenthesizedPointerDeclarator(type, true);
                nameToken = declarator.nameToken;
                name = declarator.name;
                type = declarator.type;
            } else {
                type = parsePointerDeclaratorPrefix(type);
                nameToken = cur();
                name = expectIdent();
            }
            auto existing = typedefs_.find(name);
            if (existing != typedefs_.end() && !sameType(existing->second, type)) {
                error(nameToken, "conflicting typedef declaration for: " + name);
            }
            if (globals_.count(name) || functions_.count(name) || enumConstants_.count(name)) {
                error(nameToken, "typedef name conflicts with another declaration: " + name);
            }
            typedefs_[name] = type;
            if (!match(",")) break;
        }
        expect(";");
    }

    bool isFunctionDeclarationAhead() const {
        size_t p = pos_;
        if (toks_[p].text == "extern" || toks_[p].text == "static") p++;
        if (p < toks_.size() && toks_[p].text == "__vmcc_word") return false;
        if (p >= toks_.size() || !isTypeToken(toks_[p])) return false;
        p = skipTypeAhead(p);
        if (p >= toks_.size() || toks_[p].kind != TokKind::Ident) return false;
        p++;
        return p < toks_.size() && toks_[p].text == "(";
    }

    bool functionHeaderHasBodyAhead() const {
        if (!isFunctionDeclarationAhead()) return false;
        size_t p = pos_;
        if (toks_[p].text == "extern" || toks_[p].text == "static") p++;
        p = skipTypeAhead(p);
        if (p >= toks_.size() || toks_[p].kind != TokKind::Ident) return false;
        p++;
        if (p >= toks_.size() || toks_[p].text != "(") return false;
        int depth = 0;
        for (; p < toks_.size(); ++p) {
            if (toks_[p].text == "(") depth++;
            else if (toks_[p].text == ")") {
                depth--;
                if (depth == 0) {
                    p++;
                    break;
                }
            }
        }
        if (p >= toks_.size()) return false;
        return toks_[p].text == "{";
    }

    bool isGlobalDeclarationAhead() const {
        size_t p = pos_;
        if (p < toks_.size() && (toks_[p].text == "extern" || toks_[p].text == "static")) p++;
        if (p < toks_.size() && toks_[p].text == "__vmcc_word") p++;
        if (p >= toks_.size() || !isTypeToken(toks_[p])) return false;
        p = skipTypeAhead(p);
        if (p < toks_.size() && toks_[p].text == "(" && p + 2 < toks_.size() &&
            toks_[p + 1].text == "*" && toks_[p + 2].kind == TokKind::Ident) return true;
        if (p >= toks_.size() || toks_[p].kind != TokKind::Ident) return false;
        p++;
        return p < toks_.size() && toks_[p].text != "(";
    }

    CType parseType(bool includePointerDeclarators = true) {
        bool leadingConst = false;
        bool leadingVolatile = false;
        while (cur().text == "const" || cur().text == "volatile") {
            if (match("const")) leadingConst = true;
            else { expect("volatile"); leadingVolatile = true; }
        }
        CType t;
        auto typedefIt = typedefs_.find(cur().text);
        if (cur().kind == TokKind::Ident && typedefIt != typedefs_.end()) { t = typedefIt->second; pos_++; }
        else if (cur().text == "int") { pos_++; t = makeType(TypeKind::Int); }
        else if (cur().text == "uint") { pos_++; t = makeType(TypeKind::UInt); }
        else if (cur().text == "int8") { pos_++; t = makeIntType(8, false); }
        else if (cur().text == "uint8") { pos_++; t = makeIntType(8, true); }
        else if (cur().text == "int16") { pos_++; t = makeIntType(16, false); }
        else if (cur().text == "uint16") { pos_++; t = makeIntType(16, true); }
        else if (cur().text == "int64") { pos_++; t = makeIntType(64, false); }
        else if (cur().text == "uint64") { pos_++; t = makeIntType(64, true); }
        else if (cur().text == "bool" || cur().text == "_Bool") { pos_++; t = makeBoolType(); }
        else if (cur().text == "char") { pos_++; t = makeCharType(); }
        else if (cur().text == "float") { pos_++; t = makeType(TypeKind::Float); }
        else if (cur().text == "double") { pos_++; t = makeType(TypeKind::Double); }
        else if (cur().text == "void") { pos_++; t = makeType(TypeKind::Void); }
        else if (cur().text == "enum") {
            pos_++;
            if (cur().kind != TokKind::Ident) error(cur(), "expected enum tag");
            pos_++;
            t = makeType(TypeKind::Int);
        }
        else if (cur().text == "struct" || cur().text == "union") {
            bool isUnion = cur().text == "union";
            pos_++;
            std::string tag = expectIdent();
            t = makeAggregateType(isUnion ? TypeKind::Union : TypeKind::Struct, tag);
        } else if (cur().text == "signed" || cur().text == "unsigned" ||
                   cur().text == "short" || cur().text == "long") {
            bool isUnsigned = false;
            bool sawSignedness = false;
            bool sawShort = false;
            int longCount = 0;
            bool sawInt = false;
            bool sawChar = false;
            for (;;) {
                if (cur().text == "signed" || cur().text == "unsigned") {
                    if (sawSignedness) error(cur(), "duplicate signed/unsigned specifier");
                    sawSignedness = true;
                    isUnsigned = cur().text == "unsigned";
                    pos_++;
                } else if (cur().text == "short") {
                    if (sawShort || longCount > 0 || sawChar) error(cur(), "invalid short type specifier");
                    sawShort = true;
                    pos_++;
                } else if (cur().text == "long") {
                    if (sawShort || sawChar || longCount >= 2) error(cur(), "invalid long type specifier");
                    longCount++;
                    pos_++;
                } else if (cur().text == "int") {
                    if (sawInt || sawChar) error(cur(), "invalid int type specifier");
                    sawInt = true;
                    pos_++;
                } else if (cur().text == "char") {
                    if (sawChar || sawShort || longCount > 0 || sawInt) error(cur(), "invalid char type specifier");
                    sawChar = true;
                    pos_++;
                } else {
                    break;
                }
            }
            if (sawChar) {
                if (sawSignedness) t = makeIntType(8, isUnsigned);
                else t = makeCharType();
            } else if (sawShort) {
                t = makeIntType(16, isUnsigned);
            } else if (longCount > 0) {
                t = makeIntType(64, isUnsigned);
            } else {
                t = makeIntType(32, isUnsigned);
            }
        } else {
            error(cur(), "expected type");
        }

        while (cur().text == "const" || cur().text == "volatile") {
            if (match("const")) leadingConst = true;
            else { expect("volatile"); leadingVolatile = true; }
        }
        t.isConst = t.isConst || leadingConst;
        t.isVolatile = t.isVolatile || leadingVolatile;
        if (!includePointerDeclarators) return t;
        while (match("*")) {
            t = makePointer(t);
            while (cur().text == "const" || cur().text == "volatile") {
                if (match("const")) t.isConst = true;
                else { expect("volatile"); t.isVolatile = true; }
            }
        }
        return t;
    }

    CType parsePointerDeclaratorPrefix(CType type) {
        while (match("*")) {
            type = makePointer(type);
            while (cur().text == "const" || cur().text == "volatile") {
                if (match("const")) type.isConst = true;
                else { expect("volatile"); type.isVolatile = true; }
            }
        }
        return type;
    }

    struct ParenthesizedPointerDeclarator {
        Token nameToken;
        std::string name;
        CType type = makeType(TypeKind::Int);
    };

    ParenthesizedPointerDeclarator parseParenthesizedPointerDeclarator(const CType& baseType,
                                                                       bool requireName) {
        ParenthesizedPointerDeclarator result;
        expect("(");
        expect("*");
        bool pointerConst = false;
        bool pointerVolatile = false;
        while (cur().text == "const" || cur().text == "volatile") {
            if (match("const")) pointerConst = true;
            else { expect("volatile"); pointerVolatile = true; }
        }
        result.nameToken = cur();
        if (cur().kind == TokKind::Ident) result.name = expectIdent();
        else if (requireName) error(cur(), "parenthesized pointer declarator requires a name");
        std::vector<uint32_t> objectDimensions;
        while (match("[")) {
            objectDimensions.push_back(parseArrayLengthLiteral());
            expect("]");
        }
        expect(")");

        CType target = baseType;
        if (match("(")) {
            std::vector<CType> params;
            bool variadic = false;
            if (!match(")")) {
                if (cur().text == "void" && cur(1).text == ")") {
                    pos_++;
                } else {
                    for (;;) {
                        if (match("...")) { variadic = true; break; }
                        CType param = parseType();
                        if (isVoidType(param)) error(cur(), "function parameter cannot have type void");
                        if (cur().kind == TokKind::Ident) pos_++;
                        if (match("[")) {
                            if (!match("]")) {
                                parseArrayLengthLiteral();
                                expect("]");
                            }
                            param = makePointer(param);
                        }
                        params.push_back(param);
                        if (!match(",")) break;
                    }
                }
                expect(")");
            }
            target = makeFunctionType(baseType, params, variadic);
        } else if (cur().text == "[") {
            std::vector<uint32_t> dimensions;
            while (match("[")) {
                dimensions.push_back(parseArrayLengthLiteral());
                expect("]");
            }
            for (size_t i = dimensions.size(); i-- > 0;) target = makeArray(target, dimensions[i]);
        } else {
            error(cur(), "expected function or array suffix after parenthesized pointer declarator");
        }
        result.type = makePointer(target);
        result.type.isConst = pointerConst;
        result.type.isVolatile = pointerVolatile;
        for (size_t i = objectDimensions.size(); i-- > 0;) {
            result.type = makeArray(result.type, objectDimensions[i]);
        }
        return result;
    }

    std::vector<ParamInfo> parseFunctionParamList(bool requireNames, bool* variadicOut = nullptr) {
        std::vector<ParamInfo> params;
        bool variadic = false;
        expect("(");
        if (!match(")")) {
            do {
                if (match("...")) {
                    if (params.empty()) error(cur(), "variadic function requires at least one named parameter");
                    variadic = true;
                    break;
                }
                if (cur().text == "void" && cur(1).text == ")" && params.empty()) {
                    pos_++;
                    break;
                }
                std::string pname;
                CType pt = parseType(false);
                if (cur().text == "(" && cur(1).text == "*") {
                    ParenthesizedPointerDeclarator declarator =
                        parseParenthesizedPointerDeclarator(pt, requireNames);
                    pt = declarator.type;
                    pname = declarator.name;
                } else {
                    pt = parsePointerDeclaratorPrefix(pt);
                    if (cur().kind == TokKind::Ident) pname = expectIdent();
                    else if (requireNames) error(cur(), "function definition parameter requires a name");
                }
                if (isVoidType(pt)) error(cur(), "parameter cannot have type void");
                ArrayShape array = parseArrayShape(pt, true);
                if (array.isArray) pt = makePointer(array.elementType);
                params.push_back(ParamInfo{pt, pname});
            } while (match(","));
            expect(")");
        }
        if (variadicOut) *variadicOut = variadic;
        return params;
    }

    void skipBalancedTokenBlock(const std::string& open, const std::string& close) {
        expect(open);
        int depth = 1;
        while (depth > 0) {
            if (isEnd()) error(cur(), "unexpected end of file while scanning block");
            if (cur().text == open) depth++;
            else if (cur().text == close) depth--;
            pos_++;
        }
    }

    void skipTopLevelItemForSignatureScan() {
        int parenDepth = 0;
        int bracketDepth = 0;
        int braceDepth = 0;
        while (!isEnd()) {
            if (cur().text == "(") parenDepth++;
            else if (cur().text == ")") parenDepth--;
            else if (cur().text == "[") bracketDepth++;
            else if (cur().text == "]") bracketDepth--;
            else if (cur().text == "{") braceDepth++;
            else if (cur().text == "}") {
                if (braceDepth == 0) {
                    pos_++;
                    return;
                }
                braceDepth--;
            } else if (cur().text == ";" && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) {
                pos_++;
                return;
            }
            pos_++;
        }
    }

    void skipAggregateDefinitionForSignatureScan() {
        pos_ = pos_ + 3; // struct/union NAME {
        int depth = 1;
        while (depth > 0) {
            if (isEnd()) error(cur(), "unexpected end of file while scanning aggregate definition");
            if (cur().text == "{") depth++;
            else if (cur().text == "}") depth--;
            pos_++;
        }
        if (cur().kind == TokKind::Ident) pos_++;
        if (cur().text == ";") pos_++;
    }

    bool sameFunctionSignature(const FunctionInfo& info, const CType& retType,
                               const std::vector<ParamInfo>& params, bool variadic) const {
        if (!sameType(info.returnType, retType)) return false;
        if (info.isVariadic != variadic) return false;
        if (info.paramTypes.size() != params.size()) return false;
        for (size_t i = 0; i < params.size(); ++i) {
            if (!sameType(info.paramTypes[i], params[i].type)) return false;
        }
        return true;
    }

    void registerFunctionSignature(const Token& nameToken, const std::string& name,
                                   const CType& retType, const std::vector<ParamInfo>& params,
                                   bool markDefinition, bool variadic = false) {
        if (globals_.count(name)) error(nameToken, "function name conflicts with global variable: " + name);
        auto& info = functions_[name];
        if (info.signatureKnown && !sameFunctionSignature(info, retType, params, variadic)) {
            error(nameToken, "conflicting function declaration for: " + name);
        }
        if (markDefinition && info.defined) error(nameToken, "function already defined: " + name);

        info.signatureKnown = true;
        info.isVariadic = variadic;
        info.returnType = retType;
        info.paramTypes.clear();
        for (const auto& p : params) info.paramTypes.push_back(p.type);
        if (markDefinition || info.paramNames.empty()) {
            info.paramNames.clear();
            for (const auto& p : params) info.paramNames.push_back(p.name);
        }
        if (markDefinition) info.defined = true;
    }

    void collectFunctionSignatures() {
        size_t savedPos = pos_;
        pos_ = 0;
        while (!isEnd()) {
            if (cur().text == "typedef") {
                parseTypedefDeclaration();
                continue;
            }
            if (isAggregateDefinitionAhead()) {
                skipAggregateDefinitionForSignatureScan();
                continue;
            }
            if (isEnumDefinitionAhead()) {
                skipEnumDefinitionForSignatureScan();
                continue;
            }
            if (isAggregateForwardDeclarationAhead()) {
                parseAggregateForwardDeclaration();
                continue;
            }
            if (!isFunctionDeclarationAhead()) {
                skipTopLevelItemForSignatureScan();
                continue;
            }

            if (!match("extern")) match("static");
            CType retType = parsePointerDeclaratorPrefix(parseType(false));
            Token nameToken = cur();
            std::string name = expectIdent();
            bool variadic = false;
            std::vector<ParamInfo> params = parseFunctionParamList(false, &variadic);

            bool isDefinition = cur().text == "{";
            registerFunctionSignature(nameToken, name, retType, params, false, variadic);

            if (isDefinition) skipBalancedTokenBlock("{", "}");
            else expect(";");
        }
        pos_ = savedPos;
    }

    void skipFunctionDeclarationOrDefinitionForScan() {
        if (!match("extern")) match("static");
        CType retType = parsePointerDeclaratorPrefix(parseType(false));
        expectIdent();
        parseFunctionParamList(false);
        if (cur().text == "{") skipBalancedTokenBlock("{", "}");
        else expect(";");
    }

    void requireAllExternGlobalsDefined() {
        for (const auto& kv : globals_) {
            const VarInfo& info = kv.second;
            if (!info.isGlobal || info.hasStorage) continue;
            auto tok = globalDeclTokens_.find(kv.first);
            if (tok != globalDeclTokens_.end()) {
                error(tok->second, "extern global variable declared but not defined: " + kv.first);
            }
            throw CompileError("extern global variable declared but not defined: " + kv.first);
        }
    }

    void collectGlobalDeclarations() {
        size_t savedPos = pos_;
        pos_ = 0;
        while (!isEnd()) {
            if (cur().text == "typedef") {
                parseTypedefDeclaration();
                continue;
            }
            if (isAggregateDefinitionAhead()) {
                parseAggregateDefinition();
                continue;
            }
            if (isEnumDefinitionAhead()) {
                parseEnumDefinition();
                continue;
            }
            if (isAggregateForwardDeclarationAhead()) {
                parseAggregateForwardDeclaration();
                continue;
            }
            if (isFunctionDeclarationAhead()) {
                skipFunctionDeclarationOrDefinitionForScan();
                continue;
            }
            if (isGlobalDeclarationAhead()) {
                parseGlobalDeclaration();
                continue;
            }
            skipTopLevelItemForSignatureScan();
        }
        requireAllExternGlobalsDefined();
        pos_ = savedPos;
    }

    void recordVisibleGlobalDeclaration() {
        if (!match("extern")) match("static");
        match("__vmcc_word");
        parseType(false);
        for (;;) {
            while (match("*")) {
                while (cur().text == "const" || cur().text == "volatile") pos_++;
            }
            bool insideParenthesizedDeclarator = false;
            if (cur().text == "(" && cur(1).text == "*" && cur(2).kind == TokKind::Ident) {
                pos_ += 2;
                visibleGlobals_.insert(expectIdent());
                insideParenthesizedDeclarator = true;
            } else {
                visibleGlobals_.insert(expectIdent());
            }

            int parens = insideParenthesizedDeclarator ? 1 : 0;
            int brackets = 0;
            int braces = 0;
            while (!isEnd()) {
                const std::string& token = cur().text;
                if (token == "(" ) ++parens;
                else if (token == ")") --parens;
                else if (token == "[") ++brackets;
                else if (token == "]") --brackets;
                else if (token == "{") ++braces;
                else if (token == "}") --braces;
                else if (token == "," && parens == 0 && brackets == 0 && braces == 0) {
                    pos_++;
                    break;
                } else if (token == ";" && parens == 0 && brackets == 0 && braces == 0) {
                    pos_++;
                    return;
                }
                pos_++;
            }
        }
    }

    [[noreturn]] void error(const Token& t, const std::string& msg) const {
        std::ostringstream ss;
        if (!t.file.empty()) ss << t.file << ":";
        ss << t.line << ":" << t.col << ": " << msg;
        throw CompileError(ss.str());
    }

    std::string newLabel(const std::string& prefix) {
        return "." + currentFunction_ + "." + prefix + "." + std::to_string(labelCounter_++);
    }

    std::string functionLabel(const std::string& name) {
        auto& fn = functions_[name];
        if (fn.label.empty()) fn.label = "fn_" + name;
        return fn.label;
    }

    std::string userLabel(const std::string& name) const {
        return currentFunction_ + "_label_" + name;
    }

    // ----- registers and VM memory -----
    int allocTemp() {
        for (int r = REG_TMP_FIRST; r <= REG_TMP_LAST; ++r) {
            if (!tempUsed_[r]) { tempUsed_[r] = true; return r; }
        }
        error(cur(), "ran out of temporary registers; split the expression into smaller statements");
    }

    int freeTempCount() const {
        int count = 0;
        for (int r = REG_TMP_FIRST; r <= REG_TMP_LAST; ++r) {
            if (!tempUsed_[r]) ++count;
        }
        return count;
    }

    void emitStoreFrameSpill(uint32_t slot, int reg) {
        out_.emitMov(REG_FP, REG_ADDR);
        if (slot != 0) {
            out_.emitMovI(REG_SCRATCH, slot);
            out_.emitBin(OP_ADD, REG_ADDR, REG_SCRATCH, REG_ADDR);
        }
        out_.emitStoreI(REG_ADDR, reg);
    }

    void emitLoadFrameSpill(uint32_t slot, int reg) {
        out_.emitMov(REG_FP, REG_ADDR);
        if (slot != 0) {
            out_.emitMovI(REG_SCRATCH, slot);
            out_.emitBin(OP_ADD, REG_ADDR, REG_SCRATCH, REG_ADDR);
        }
        out_.emitLoadI(reg, REG_ADDR);
    }

    SavedExpr saveExprAcrossNestedParse(Expr value, bool force = false) {
        SavedExpr saved;
        saved.value = value;
        if (currentFunction_.empty() || (!force && freeTempCount() >= 12)) return saved;

        if (value.isLValue && value.lvalue.addrReg >= 0) {
            saved.addressSlot = allocFrameSlots(1);
            emitStoreFrameSpill(saved.addressSlot, value.lvalue.addrReg);
            freeTemp(value.lvalue.addrReg);
            saved.value.lvalue.addrReg = -1;
            return saved;
        }
        if (value.reg >= 0) {
            saved.lowSlot = allocFrameSlots(1);
            emitStoreFrameSpill(saved.lowSlot, value.reg);
            freeTemp(value.reg);
            saved.value.reg = -1;
        }
        if (value.regHi >= 0) {
            saved.highSlot = allocFrameSlots(1);
            emitStoreFrameSpill(saved.highSlot, value.regHi);
            freeTemp(value.regHi);
            saved.value.regHi = -1;
        }
        return saved;
    }

    Expr restoreExprAfterNestedParse(SavedExpr saved) {
        const uint32_t none = std::numeric_limits<uint32_t>::max();
        if (saved.addressSlot != none) {
            int reg = allocTemp();
            emitLoadFrameSpill(saved.addressSlot, reg);
            saved.value.lvalue.addrReg = reg;
            addFreeFrameRange(saved.addressSlot, 1);
        }
        if (saved.lowSlot != none) {
            int reg = allocTemp();
            emitLoadFrameSpill(saved.lowSlot, reg);
            saved.value.reg = reg;
            addFreeFrameRange(saved.lowSlot, 1);
        }
        if (saved.highSlot != none) {
            int reg = allocTemp();
            emitLoadFrameSpill(saved.highSlot, reg);
            saved.value.regHi = reg;
            addFreeFrameRange(saved.highSlot, 1);
        }
        return saved.value;
    }

    bool savedExprUsesFrame(const SavedExpr& saved) const {
        const uint32_t none = std::numeric_limits<uint32_t>::max();
        return saved.lowSlot != none || saved.highSlot != none || saved.addressSlot != none;
    }

    void discardSavedExpr(SavedExpr saved) {
        const uint32_t none = std::numeric_limits<uint32_t>::max();
        if (saved.addressSlot != none) addFreeFrameRange(saved.addressSlot, 1);
        else if (saved.value.isLValue) freeLValue(saved.value.lvalue);
        if (saved.lowSlot != none) addFreeFrameRange(saved.lowSlot, 1);
        else freeTemp(saved.value.reg);
        if (saved.highSlot != none) addFreeFrameRange(saved.highSlot, 1);
        else freeTemp(saved.value.regHi);
    }

    template<class ParseNested>
    Expr parseNestedPreserving(Expr& live, ParseNested parseNested) {
        SavedExpr saved = saveExprAcrossNestedParse(live);
        Expr nested = parseNested();
        live = restoreExprAfterNestedParse(std::move(saved));
        return nested;
    }

    void freeTemp(int r) {
        if (r >= REG_TMP_FIRST && r <= REG_TMP_LAST) tempUsed_[r] = false;
    }

    void freeLValue(const LValue& lv) { freeTemp(lv.addrReg); }

    void freeExpr(Expr e) {
        freeTemp(e.reg);
        freeTemp(e.regHi);
        if (e.isLValue) freeLValue(e.lvalue);
    }

    Expr makeConstExpr(uint32_t value, const CType& type) const {
        Expr e;
        e.type = type;
        e.isConst = true;
        e.constValue = value;
        return e;
    }

    Expr makeConstExpr64(uint64_t value, const CType& type) const {
        Expr e;
        e.type = type;
        e.isConst = true;
        e.constHigh = static_cast<uint32_t>(value >> 32);
        e.constValue = static_cast<uint32_t>(value);
        return e;
    }

    uint64_t constAsU64(const Expr& e) const {
        return (static_cast<uint64_t>(e.constHigh) << 32) | e.constValue;
    }

    int64_t constAsI64(const Expr& e) const {
        return static_cast<int64_t>(constAsU64(e));
    }

    Expr materializeConst(Expr e) {
        if (e.isConst && !e.isLValue && e.reg < 0) {
            int r = allocTemp();
            if (isWideScalar(e.type)) {
                int hi = allocTemp();
                out_.emitMovI(hi, e.constHigh);
                out_.emitMovI(r, e.constValue);
                e.regHi = hi;
                e.reg = r;
            } else {
                out_.emitMovI(r, e.constValue);
                e.reg = r;
            }
        }
        return e;
    }

    bool isPlainConst(const Expr& e) const {
        return e.isConst && !e.isLValue && e.reg < 0 && e.regHi < 0;
    }

    bool constIsZero(const Expr& e) const {
        if (!isPlainConst(e)) return false;
        if (e.type.kind == TypeKind::Float) return bitsToFloat(e.constValue) == 0.0f;
        if (e.type.kind == TypeKind::Double) return bitsToDouble(constAsU64(e)) == 0.0;
        return e.constValue == 0u && e.constHigh == 0u;
    }

    bool constIsOne(const Expr& e) const {
        if (!isPlainConst(e)) return false;
        if (e.type.kind == TypeKind::Float) return bitsToFloat(e.constValue) == 1.0f;
        if (e.type.kind == TypeKind::Double) return bitsToDouble(constAsU64(e)) == 1.0;
        return e.constValue == 1u && e.constHigh == 0u;
    }

    int32_t constAsI32(const Expr& e) const {
        return static_cast<int32_t>(e.constValue);
    }

    uint32_t truncDivS32Const(uint32_t aRaw, uint32_t bRaw) const {
        int32_t a = static_cast<int32_t>(aRaw);
        int32_t b = static_cast<int32_t>(bRaw);
        if (b == 0 || (a == std::numeric_limits<int32_t>::min() && b == -1)) return 0u;
        return static_cast<uint32_t>(a / b);
    }

    uint32_t truncModS32Const(uint32_t aRaw, uint32_t bRaw) const {
        int32_t a = static_cast<int32_t>(aRaw);
        int32_t b = static_cast<int32_t>(bRaw);
        if (b == 0 || (a == std::numeric_limits<int32_t>::min() && b == -1)) return 0u;
        int32_t q = a / b;
        return static_cast<uint32_t>(a - q * b);
    }

    uint64_t truncDivS64Const(uint64_t aRaw, uint64_t bRaw) const {
        int64_t a = static_cast<int64_t>(aRaw);
        int64_t b = static_cast<int64_t>(bRaw);
        if (b == 0 || (a == std::numeric_limits<int64_t>::min() && b == -1)) return 0ull;
        return static_cast<uint64_t>(a / b);
    }

    uint64_t truncModS64Const(uint64_t aRaw, uint64_t bRaw) const {
        int64_t a = static_cast<int64_t>(aRaw);
        int64_t b = static_cast<int64_t>(bRaw);
        if (b == 0 || (a == std::numeric_limits<int64_t>::min() && b == -1)) return 0ull;
        int64_t q = a / b;
        return static_cast<uint64_t>(a - q * b);
    }

    bool constTruthyValue(const Expr& e) const {
        if (e.type.kind == TypeKind::Float) return bitsToFloat(e.constValue) != 0.0f;
        if (e.type.kind == TypeKind::Double) return bitsToDouble(constAsU64(e)) != 0.0;
        return e.constValue != 0u || e.constHigh != 0u;
    }

    int liveTemps() const {
        int n = 0;
        for (int r = REG_TMP_FIRST; r <= REG_TMP_LAST; ++r) if (tempUsed_[r]) n++;
        return n;
    }

    std::vector<int> liveTempRegs() const {
        std::vector<int> regs;
        for (int r = REG_TMP_FIRST; r <= REG_TMP_LAST; ++r) {
            if (tempUsed_[r]) regs.push_back(r);
        }
        return regs;
    }

    uint32_t addWordsChecked(uint32_t a, uint32_t b, const char* what) const {
        if (a > std::numeric_limits<uint32_t>::max() - b) {
            throw CompileError(std::string(what) + " overflow");
        }
        return a + b;
    }

    uint32_t staticStackPeakFor(const std::string& fn,
                                std::unordered_map<std::string, int>& state,
                                std::unordered_map<std::string, uint32_t>& memo,
                                bool& recursive) const {
        auto sit = state.find(fn);
        if (sit != state.end()) {
            if (sit->second == 1) {
                recursive = true;
                return 0;
            }
            if (sit->second == 2) {
                auto mit = memo.find(fn);
                return mit == memo.end() ? 0 : mit->second;
            }
        }

        state[fn] = 1;
        uint32_t insidePeak = 0;
        for (const CallSiteInfo& site : callSites_) {
            if (site.caller != fn) continue;
            auto fit = functions_.find(site.callee);
            if (fit == functions_.end() || !fit->second.defined) continue;
            uint32_t childInside = staticStackPeakFor(site.callee, state, memo, recursive);
            uint32_t childActivation = addWordsChecked(2, fit->second.frameSize, "stack estimate");
            uint32_t atCall = addWordsChecked(site.transientWords, childActivation, "stack estimate");
            atCall = addWordsChecked(atCall, childInside, "stack estimate");
            insidePeak = std::max(insidePeak, atCall);
        }
        state[fn] = 2;
        memo[fn] = insidePeak;
        return insidePeak;
    }

    uint32_t calculateRequiredMemoryWords() const {
        uint32_t stackWords = 0;
        auto mainIt = functions_.find("main");
        if (mainIt != functions_.end() && mainIt->second.defined) {
            std::unordered_map<std::string, int> state;
            std::unordered_map<std::string, uint32_t> memo;
            bool recursive = false;
            uint32_t mainActivation = addWordsChecked(2, mainIt->second.frameSize, "stack estimate");
            uint32_t staticPeak = addWordsChecked(mainActivation, staticStackPeakFor("main", state, memo, recursive), "stack estimate");
            stackWords = staticPeak;
            if (recursive && !useStackReserve_) {
                throw CompileError("recursive call graph requires --stack-words to choose a runtime stack reserve");
            }
        }
        if (useStackReserve_) stackWords = std::max(stackWords, stackReserveWords_);
        return addWordsChecked(stackBase_, stackWords, "memory requirement");
    }

    std::string aggregateKey(const CType& t) const {
        return std::string(t.kind == TypeKind::Union ? "union " : "struct ") + t.tag;
    }

    const AggregateInfo& findAggregate(const CType& t) const {
        auto it = aggregates_.find(aggregateKey(t));
        if (it == aggregates_.end()) throw CompileError("unknown aggregate type: " + typeName(t));
        return it->second;
    }

    uint32_t typeSize(const CType& t) const {
        switch (t.kind) {
            case TypeKind::Void:
                throw CompileError("void has no storage size");
            case TypeKind::Int:
            case TypeKind::UInt:
                if (t.bits != 8 && t.bits != 16 && t.bits != 32 && t.bits != 64) {
                    throw CompileError("unsupported integer width");
                }
                return t.bits == 64 ? 2u : 1u;
            case TypeKind::Float:
                return 1;
            case TypeKind::Double:
                return 2;
            case TypeKind::Pointer:
                return 1;
            case TypeKind::Array: {
                if (!t.pointee || t.arrayLength == 0) throw CompileError("invalid array type");
                uint64_t bytes = static_cast<uint64_t>(typeSizeBytes(*t.pointee)) * t.arrayLength;
                if (bytes > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) * 4u) {
                    throw CompileError("array type size overflow");
                }
                return static_cast<uint32_t>((bytes + 3u) / 4u);
            }
            case TypeKind::Function:
                throw CompileError("function type has no object size");
            case TypeKind::Struct:
            case TypeKind::Union:
                return findAggregate(t).size;
        }
        throw CompileError("internal error: invalid type size");
    }

    uint32_t typeSizeBytes(const CType& t) const {
        if (isArrayType(t)) {
            if (!t.pointee || t.arrayLength == 0) throw CompileError("invalid array type");
            uint64_t bytes = static_cast<uint64_t>(typeSizeBytes(*t.pointee)) * t.arrayLength;
            if (bytes > std::numeric_limits<uint32_t>::max()) throw CompileError("array byte size overflow");
            return static_cast<uint32_t>(bytes);
        }
        if (isSubWordInteger(t)) return t.bits / 8u;
        uint32_t words = typeSize(t);
        if (words > std::numeric_limits<uint32_t>::max() / 4u) {
            throw CompileError("type byte size overflow");
        }
        return words * 4u;
    }

    bool isPackedElementType(const CType& t) const {
        return isSubWordInteger(t);
    }

    uint32_t packedElementsPerWord(const CType& t) const {
        if (!isPackedElementType(t)) return 1;
        return 32u / t.bits;
    }

    uint32_t storageBits(const CType& t) const {
        return isInteger(t) ? t.bits : 32u;
    }

    uint32_t intMask(const CType& t) const {
        if (!isInteger(t) || t.bits >= 32) return 0xFFFFFFFFu;
        return (1u << t.bits) - 1u;
    }

    uint64_t intMask64(const CType& t) const {
        if (!isInteger(t) || t.bits >= 64) return 0xFFFFFFFFFFFFFFFFull;
        return (1ull << t.bits) - 1ull;
    }

    uint32_t truncateConstToType(uint32_t value, const CType& target) const {
        if (target.isBool) return value != 0 ? 1u : 0u;
        if (isInteger(target) && target.bits < 32) return value & intMask(target);
        return value;
    }

    uint64_t truncateConst64ToType(uint64_t value, const CType& target) const {
        if (target.isBool) return value != 0 ? 1ull : 0ull;
        if (isInteger(target) && target.bits < 64) return value & intMask64(target);
        return value;
    }

    uint32_t packConstInLane0(uint32_t value, const CType& target) const {
        uint32_t bits = storageBits(target);
        uint32_t v = truncateConstToType(value, target);
        if (isPackedElementType(target)) return v << (32u - bits);
        return v;
    }

    uint32_t packConstArrayElement(uint32_t word, uint32_t index, uint32_t value, const CType& elemType) const {
        if (!isPackedElementType(elemType)) return value;
        uint32_t bits = storageBits(elemType);
        uint32_t elems = packedElementsPerWord(elemType);
        uint32_t lane = index % elems;
        uint32_t shift = (elems - 1u - lane) * bits;
        uint32_t mask = intMask(elemType) << shift;
        uint32_t v = truncateConstToType(value, elemType) << shift;
        return (word & ~mask) | v;
    }

    AddressMode scalarAddressMode(const CType& t, bool compact = false, bool wordReserved = false) const {
        if (!isPackedElementType(t)) return AddressMode::Word;
        if (wordReserved) return AddressMode::WordSmall;
        return compact ? AddressMode::PackedIndex : AddressMode::PackedWord0;
    }

    uint32_t storageSlots(const CType& type, uint32_t length, bool isArray) const {
        uint32_t elemSlots = typeSize(type);
        if (!isArray) return elemSlots;
        if (isArrayType(type)) {
            uint64_t bytes = static_cast<uint64_t>(typeSizeBytes(type)) * length;
            if (bytes > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) * 4u) {
                throw CompileError("array storage size overflow");
            }
            return static_cast<uint32_t>((bytes + 3u) / 4u);
        }
        if (isPackedElementType(type)) {
            uint32_t elems = packedElementsPerWord(type);
            return (length + elems - 1u) / elems;
        }
        if (length > std::numeric_limits<uint32_t>::max() / elemSlots) {
            throw CompileError("array storage size overflow");
        }
        return length * elemSlots;
    }

    struct ArrayShape {
        bool isArray = false;
        bool inferredOuter = false;
        uint32_t outerLength = 1;
        CType elementType = makeType(TypeKind::Int);
    };

    ArrayShape parseArrayShape(const CType& baseType, bool allowInferredOuter) {
        ArrayShape shape;
        shape.elementType = baseType;
        if (isArrayType(baseType)) {
            if (!baseType.pointee || baseType.arrayLength == 0) error(cur(), "invalid array declarator");
            shape.isArray = true;
            shape.outerLength = baseType.arrayLength;
            shape.elementType = *baseType.pointee;
            return shape;
        }
        if (!match("[")) return shape;
        shape.isArray = true;
        std::vector<uint32_t> dimensions;
        if (match("]")) {
            if (!allowInferredOuter) error(cur(), "only the outermost object array dimension may be omitted");
            shape.inferredOuter = true;
            dimensions.push_back(0);
        } else {
            dimensions.push_back(parseArrayLengthLiteral());
            expect("]");
        }
        while (match("[")) {
            if (match("]")) error(cur(), "inner array dimensions require a constant size");
            dimensions.push_back(parseArrayLengthLiteral());
            expect("]");
        }
        for (size_t i = dimensions.size(); i-- > 1;) {
            shape.elementType = makeArray(shape.elementType, dimensions[i]);
        }
        shape.outerLength = dimensions.front();
        return shape;
    }

    void parseAggregateDefinition() {
        bool isUnion = cur().text == "union";
        expect(isUnion ? "union" : "struct");
        std::string tag = expectIdent();
        std::string key = std::string(isUnion ? "union " : "struct ") + tag;
        if (aggregates_.count(key)) error(cur(), "aggregate already defined: " + key);

        AggregateInfo ag;
        ag.isUnion = isUnion;
        uint32_t packedFieldWord = std::numeric_limits<uint32_t>::max();
        uint8_t packedFieldBytesUsed = 4;
        uint32_t bitFieldWord = std::numeric_limits<uint32_t>::max();
        uint8_t bitFieldBitsUsed = 32;
        expect("{");
        while (!match("}")) {
            if (isEnd()) error(cur(), "unexpected end of file inside aggregate definition");
            bool wordReserved = match("__vmcc_word");
            CType fieldBaseType = parseType(false);
            for (;;) {
            CType fieldType = parsePointerDeclaratorPrefix(fieldBaseType);
            if (containsVolatileQualification(fieldType)) hasVolatileObject_ = true;
            if (isVoidType(fieldType)) error(cur(), "field cannot have type void");
            std::string fieldName = expectIdent();
            bool isBitField = match(":");
            uint8_t bitWidth = 0;
            if (isBitField) {
                if (!isInteger(fieldType) || fieldType.bits > 32) error(cur(), "bit-field requires an integer type no wider than 32 bits");
                Expr width = parseConstantExpression();
                if (!isInteger(width.type) || constAsU64(width) == 0 || constAsU64(width) > fieldType.bits) {
                    error(cur(), "bit-field width must be between 1 and the declared type width");
                }
                bitWidth = static_cast<uint8_t>(constAsU64(width));
            }
            ArrayShape array = isBitField ? ArrayShape{} : parseArrayShape(fieldType, false);
            if (isBitField) array.elementType = fieldType;
            fieldType = array.elementType;
            uint32_t length = array.outerLength;
            bool isArray = array.isArray;
            if (ag.fieldByName.count(fieldName)) error(cur(), "duplicate field: " + fieldName);
            if (wordReserved && (isBitField || isArray || !isPackedElementType(fieldType))) {
                error(cur(), "__vmcc_word requires a scalar 8-bit or 16-bit integer type");
            }
            uint32_t slots = storageSlots(fieldType, length, isArray);
            bool compactScalar = isPackedElementType(fieldType) && !isArray && !wordReserved;
            uint32_t offset = 0;
            uint8_t byteOffset = 0;
            uint8_t bitOffset = 0;
            if (isBitField && isUnion) {
                offset = 0;
                ag.size = std::max(ag.size, 1u);
            } else if (isBitField) {
                packedFieldWord = std::numeric_limits<uint32_t>::max();
                packedFieldBytesUsed = 4;
                if (bitFieldWord == std::numeric_limits<uint32_t>::max() ||
                    static_cast<uint32_t>(bitFieldBitsUsed) + bitWidth > 32u) {
                    bitFieldWord = ag.size++;
                    bitFieldBitsUsed = 0;
                }
                offset = bitFieldWord;
                bitOffset = bitFieldBitsUsed;
                bitFieldBitsUsed = static_cast<uint8_t>(bitFieldBitsUsed + bitWidth);
            } else if (isUnion) {
                offset = 0;
                if (wordReserved) byteOffset = static_cast<uint8_t>(4u - typeSizeBytes(fieldType));
                ag.size = std::max(ag.size, slots);
            } else if (compactScalar) {
                bitFieldWord = std::numeric_limits<uint32_t>::max();
                bitFieldBitsUsed = 32;
                uint8_t bytes = static_cast<uint8_t>(typeSizeBytes(fieldType));
                uint8_t aligned = static_cast<uint8_t>((packedFieldBytesUsed + bytes - 1u) & ~(bytes - 1u));
                if (packedFieldWord == std::numeric_limits<uint32_t>::max() || aligned + bytes > 4u) {
                    packedFieldWord = ag.size++;
                    packedFieldBytesUsed = 0;
                    aligned = 0;
                }
                offset = packedFieldWord;
                byteOffset = aligned;
                packedFieldBytesUsed = static_cast<uint8_t>(aligned + bytes);
            } else {
                packedFieldWord = std::numeric_limits<uint32_t>::max();
                packedFieldBytesUsed = 4;
                bitFieldWord = std::numeric_limits<uint32_t>::max();
                bitFieldBitsUsed = 32;
                offset = ag.size;
                ag.size += slots;
                if (wordReserved) byteOffset = static_cast<uint8_t>(4u - typeSizeBytes(fieldType));
            }
            FieldInfo f{fieldName, fieldType, offset, byteOffset, length, isArray,
                        compactScalar, wordReserved, isBitField, bitOffset, bitWidth};
            ag.fieldByName[fieldName] = ag.fields.size();
            ag.fields.push_back(f);
            if (!match(",")) break;
            }
            expect(";");
        }
        if (ag.size == 0) error(cur(), "aggregate must contain at least one field");
        expect(";");
        aggregates_[key] = std::move(ag);
    }

    void parseEnumDefinition() {
        expect("enum");
        std::string tag;
        if (cur().kind == TokKind::Ident) tag = expectIdent();
        if (!tag.empty() && enumTags_.count(tag)) error(cur(), "enum already defined: " + tag);
        expect("{");
        int64_t nextValue = 0;
        bool sawValue = false;
        while (!match("}")) {
            Token nameToken = cur();
            std::string name = expectIdent();
            if (enumConstants_.count(name) || globals_.count(name) || functions_.count(name)) {
                error(nameToken, "enumerator name already declared: " + name);
            }
            int64_t value = nextValue;
            if (match("=")) {
                Expr constant = parseConstantExpression();
                if (!isPlainConst(constant) || !isInteger(constant.type)) {
                    error(nameToken, "enumerator value must be an integer constant expression");
                }
                if (isWideInteger(constant.type)) value = constAsI64(constant);
                else if (constant.type.kind == TypeKind::UInt) value = static_cast<int64_t>(constant.constValue);
                else value = static_cast<int32_t>(constant.constValue);
            }
            if (value < std::numeric_limits<int32_t>::min() || value > std::numeric_limits<int32_t>::max()) {
                error(nameToken, "enumerator value is outside this target's int range");
            }
            enumConstants_[name] = makeConstExpr(static_cast<uint32_t>(value), makeType(TypeKind::Int));
            sawValue = true;
            nextValue = value + 1;
            if (match("}")) break;
            expect(",");
            if (match("}")) break;
        }
        if (!sawValue) error(cur(), "enum must contain at least one enumerator");
        expect(";");
        if (!tag.empty()) enumTags_.insert(tag);
    }

    void emitFunctionPrologue() {
        currentFrameSizePatch_ = out_.emitEnterPatch();
    }

    void patchFunctionFrameSize() {
        if (currentFrameSize_ > 0xFFFFu) error(cur(), "function frame exceeds ENTER's 65535-slot limit");
        out_.patchU16(currentFrameSizePatch_, static_cast<uint16_t>(currentFrameSize_));
    }

    void emitFunctionEpilogue() {
        out_.emitLeave();
    }

    LocalScope& currentLocalScope() {
        if (localScopes_.empty()) throw CompileError("internal error: missing local scope");
        return localScopes_.back();
    }

    const VarInfo* findLocalVarInfoPtr(const std::string& name) const {
        for (auto it = localScopes_.rbegin(); it != localScopes_.rend(); ++it) {
            auto found = it->vars.find(name);
            if (found != it->vars.end()) return &found->second;
        }
        return nullptr;
    }

    const VarInfo* findVisibleVarInfoPtr(const std::string& name) const {
        if (const VarInfo* local = findLocalVarInfoPtr(name)) return local;
        auto global = globals_.find(name);
        if (global == globals_.end() || !global->second.hasStorage) return nullptr;
        if (!currentFunction_.empty() && !visibleGlobals_.count(name)) return nullptr;
        return &global->second;
    }

    void addFreeFrameRange(uint32_t offset, uint32_t slots) {
        if (slots == 0) return;
        freeFrameRanges_.push_back(FrameRange{offset, slots});
        std::sort(freeFrameRanges_.begin(), freeFrameRanges_.end(),
                  [](const FrameRange& a, const FrameRange& b) { return a.offset < b.offset; });
        std::vector<FrameRange> merged;
        for (const FrameRange& r : freeFrameRanges_) {
            if (merged.empty()) {
                merged.push_back(r);
                continue;
            }
            FrameRange& last = merged.back();
            uint32_t lastEnd = last.offset + last.slots;
            if (lastEnd >= r.offset) {
                uint32_t rEnd = r.offset + r.slots;
                if (rEnd > lastEnd) last.slots = rEnd - last.offset;
            } else {
                merged.push_back(r);
            }
        }
        freeFrameRanges_ = std::move(merged);
    }

    uint32_t allocFrameSlots(uint32_t slots) {
        for (size_t i = 0; i < freeFrameRanges_.size(); ++i) {
            FrameRange& r = freeFrameRanges_[i];
            if (r.slots < slots) continue;
            uint32_t offset = r.offset;
            r.offset += slots;
            r.slots -= slots;
            if (r.slots == 0) freeFrameRanges_.erase(freeFrameRanges_.begin() + static_cast<std::ptrdiff_t>(i));
            return offset;
        }
        if (nextFrameOffset_ > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) - slots) {
            error(cur(), "VM frame size overflow");
        }
        uint32_t offset = nextFrameOffset_;
        nextFrameOffset_ += slots;
        currentFrameSize_ = std::max(currentFrameSize_, offset + slots - 1u);
        if (currentFrameSize_ > 0xFFFFu) error(cur(), "function frame exceeds ENTER's 65535-slot limit");
        return offset;
    }

    void pushLocalScope() {
        localScopes_.push_back(LocalScope{});
    }

    void popLocalScope() {
        if (localScopes_.empty()) throw CompileError("internal error: local scope underflow");
        LocalScope scope = std::move(localScopes_.back());
        localScopes_.pop_back();
        for (const FrameRange& r : scope.ownedFrameRanges) addFreeFrameRange(r.offset, r.slots);
    }

    uint32_t allocVar(const std::string& name, const CType& type, uint32_t length = 1,
                      bool isArray = false, bool wordReserved = false) {
        if (isVoidType(type)) error(cur(), "variables cannot have type void");
        if (containsVolatileQualification(type)) hasVolatileObject_ = true;
        LocalScope& scope = currentLocalScope();
        if (scope.vars.count(name)) error(cur(), "variable already declared in this scope: " + name);
        if (length == 0) error(cur(), "array length must be greater than zero");
        if (wordReserved && (isArray || !isPackedElementType(type))) {
            error(cur(), "__vmcc_word requires a scalar 8-bit or 16-bit integer type");
        }

        uint32_t slots = storageSlots(type, length, isArray);
        uint32_t offset = 0;
        uint8_t byteOffset = 0;
        bool compactScalar = isPackedElementType(type) && !isArray && !wordReserved;
        if (compactScalar) {
            uint8_t bytes = static_cast<uint8_t>(typeSizeBytes(type));
            uint8_t aligned = static_cast<uint8_t>((scope.packedBytesUsed + bytes - 1u) & ~(bytes - 1u));
            if (scope.packedFrameOffset == 0 || aligned + bytes > 4u) {
                scope.packedFrameOffset = allocFrameSlots(1);
                scope.packedBytesUsed = 0;
                aligned = 0;
                scope.ownedFrameRanges.push_back(FrameRange{scope.packedFrameOffset, 1});
            }
            offset = scope.packedFrameOffset;
            byteOffset = aligned;
            scope.packedBytesUsed = static_cast<uint8_t>(aligned + bytes);
        } else {
            offset = allocFrameSlots(slots);
            if (wordReserved) byteOffset = static_cast<uint8_t>(4u - typeSizeBytes(type));
            scope.ownedFrameRanges.push_back(FrameRange{offset, slots});
        }
        VarInfo v;
        v.frameOffset = static_cast<int32_t>(offset);
        v.byteOffset = byteOffset;
        v.length = length;
        v.isArray = isArray;
        v.compactScalar = compactScalar;
        v.wordReserved = wordReserved;
        v.type = type;
        scope.vars[name] = v;
        return offset;
    }

    void addParamVar(const std::string& name, const CType& type, int32_t frameOffset) {
        LocalScope& scope = currentLocalScope();
        if (containsVolatileQualification(type)) hasVolatileObject_ = true;
        if (scope.vars.count(name)) error(cur(), "parameter already declared in this function: " + name);
        VarInfo v;
        v.frameOffset = frameOffset;
        v.length = 1;
        if (isPackedElementType(type)) {
            v.byteOffset = static_cast<uint8_t>(4u - typeSizeBytes(type));
            v.wordReserved = true;
        }
        v.type = type;
        scope.vars[name] = v;
    }

    void checkGlobalDeclarationCompatible(const Token& nameToken, const std::string& name,
                                          const VarInfo& existing, const CType& type,
                                          uint32_t length, bool isArray, bool hasKnownLength,
                                          bool wordReserved) {
        if (!sameType(existing.type, type) || existing.isArray != isArray) {
            error(nameToken, "conflicting global declaration for: " + name);
        }
        if (existing.wordReserved != wordReserved) {
            error(nameToken, "conflicting __vmcc_word declaration for: " + name);
        }
        if (existing.hasKnownLength && hasKnownLength && existing.length != length) {
            error(nameToken, "conflicting global array length for: " + name);
        }
    }

    void declareExternGlobal(const Token& nameToken, const std::string& name, const CType& type,
                             uint32_t length = 1, bool isArray = false, bool hasKnownLength = true,
                             bool wordReserved = false) {
        if (isVoidType(type)) error(nameToken, "global variables cannot have type void");
        if (containsVolatileQualification(type)) hasVolatileObject_ = true;
        if (length == 0 && hasKnownLength) error(nameToken, "array length must be greater than zero");
        if (wordReserved && (isArray || !isPackedElementType(type))) {
            error(nameToken, "__vmcc_word requires a scalar 8-bit or 16-bit integer type");
        }
        if (functions_.count(name) && functions_[name].signatureKnown) error(nameToken, "global name conflicts with function: " + name);

        auto it = globals_.find(name);
        if (it != globals_.end()) {
            checkGlobalDeclarationCompatible(nameToken, name, it->second, type, length, isArray, hasKnownLength, wordReserved);
            if (!it->second.hasKnownLength && hasKnownLength) {
                it->second.length = length;
                it->second.hasKnownLength = true;
            }
            return;
        }

        VarInfo v;
        v.length = hasKnownLength ? length : 0;
        v.isArray = isArray;
        v.isGlobal = true;
        v.hasStorage = false;
        v.hasKnownLength = hasKnownLength;
        v.wordReserved = wordReserved;
        v.type = type;
        globals_[name] = v;
        globalDeclTokens_[name] = nameToken;
    }

    uint32_t allocGlobal(const Token& nameToken, const std::string& name, const CType& type,
                         uint32_t length = 1, bool isArray = false, bool wordReserved = false) {
        if (isVoidType(type)) error(nameToken, "global variables cannot have type void");
        if (containsVolatileQualification(type)) hasVolatileObject_ = true;
        if (length == 0) error(nameToken, "array length must be greater than zero");
        if (functions_.count(name) && functions_[name].signatureKnown) error(nameToken, "global name conflicts with function: " + name);

        auto existing = globals_.find(name);
        if (existing != globals_.end()) {
            if (existing->second.hasStorage) error(nameToken, "global variable already defined: " + name);
            checkGlobalDeclarationCompatible(nameToken, name, existing->second, type, length, isArray, true, wordReserved);
        }

        uint32_t slots = storageSlots(type, length, isArray);
        if (wordReserved && (isArray || !isPackedElementType(type))) {
            error(nameToken, "__vmcc_word requires a scalar 8-bit or 16-bit integer type");
        }
        bool compactScalar = isPackedElementType(type) && !isArray && !wordReserved;
        uint32_t addr = 0;
        uint8_t byteOffset = 0;
        if (compactScalar) {
            uint8_t bytes = static_cast<uint8_t>(typeSizeBytes(type));
            uint8_t aligned = static_cast<uint8_t>((packedGlobalBytesUsed_ + bytes - 1u) & ~(bytes - 1u));
            if (packedGlobalAddr_ == 0 || aligned + bytes > 4u) {
                if (nextGlobalAddr_ == std::numeric_limits<uint32_t>::max()) error(cur(), "global storage address overflow");
                packedGlobalAddr_ = nextGlobalAddr_++;
                packedGlobalBytesUsed_ = 0;
                aligned = 0;
            }
            addr = packedGlobalAddr_;
            byteOffset = aligned;
            packedGlobalBytesUsed_ = static_cast<uint8_t>(aligned + bytes);
        } else {
            if (nextGlobalAddr_ > std::numeric_limits<uint32_t>::max() - slots) {
                error(cur(), "global storage address overflow");
            }
            addr = nextGlobalAddr_;
            nextGlobalAddr_ += slots;
            if (wordReserved) byteOffset = static_cast<uint8_t>(4u - typeSizeBytes(type));
        }

        VarInfo v;
        if (existing != globals_.end()) v = existing->second;
        v.globalAddr = addr;
        v.byteOffset = byteOffset;
        v.length = length;
        v.isArray = isArray;
        v.isGlobal = true;
        v.hasStorage = true;
        v.hasKnownLength = true;
        v.compactScalar = compactScalar;
        v.wordReserved = wordReserved;
        v.type = type;
        globals_[name] = v;

        GlobalInit init;
        init.name = name;
        init.addr = addr;
        init.slots = slots;
        init.words.assign(slots, 0u);
        globalInits_.push_back(std::move(init));
        return addr;
    }

    GlobalInit& lastGlobalInit() {
        if (globalInits_.empty()) throw CompileError("internal error: missing global initializer record");
        return globalInits_.back();
    }

    VarInfo findVarInfo(const std::string& name) {
        if (const VarInfo* local = findLocalVarInfoPtr(name)) return *local;
        auto git = globals_.find(name);
        if (git != globals_.end()) {
            if (!git->second.hasStorage) error(cur(), "extern global variable declared but not defined: " + name);
            if (!currentFunction_.empty() && !visibleGlobals_.count(name)) error(cur(), "unknown variable: " + name);
            return git->second;
        }
        error(cur(), "unknown variable: " + name);
    }

    VarInfo findScalarVarInfo(const std::string& name) {
        VarInfo v = findVarInfo(name);
        if (v.isArray) error(cur(), "array name used without an index: " + name);
        return v;
    }

    VarInfo findArrayVar(const std::string& name) {
        VarInfo v = findVarInfo(name);
        if (!v.isArray) error(cur(), "scalar variable used as an array: " + name);
        return v;
    }

    void emitAddressForFrameOffset(int32_t offset, int dstReg) {
        out_.emitMov(REG_FP, dstReg);
        if (offset != 0) {
            out_.emitMovI(REG_SCRATCH, static_cast<uint32_t>(offset));
            out_.emitBin(OP_ADD, dstReg, REG_SCRATCH, dstReg);
        }
    }

    void emitAddressForVar(const VarInfo& v, int dstReg) {
        if (v.isGlobal) out_.emitMovI(dstReg, v.globalAddr);
        else emitAddressForFrameOffset(v.frameOffset, dstReg);
        if (v.compactScalar) {
            uint32_t elems = packedElementsPerWord(v.type);
            out_.emitMovI(REG_SCRATCH, elems);
            out_.emitBin(OP_MUL, dstReg, REG_SCRATCH, dstReg);
            uint32_t lane = v.byteOffset / typeSizeBytes(v.type);
            if (lane != 0) {
                out_.emitMovI(REG_SCRATCH, lane);
                out_.emitBin(OP_ADD, dstReg, REG_SCRATCH, dstReg);
            }
        }
    }

    InlineArg* findInlineArg(const std::string& name) {
        for (auto it = inlineArgScopes_.rbegin(); it != inlineArgScopes_.rend(); ++it) {
            auto found = it->find(name);
            if (found != it->end()) return &found->second;
        }
        return nullptr;
    }

    Expr makeInlineArgExpr(const InlineArg& arg) {
        const Expr& value = arg.value;
        if (isPlainConst(value)) return value;
        if (value.reg < 0 || value.isLValue) {
            throw CompileError("internal error: inline argument was not materialized");
        }
        int r = allocTemp();
        int hi = -1;
        if (isWideScalar(value.type)) {
            if (value.regHi < 0) throw CompileError("internal error: wide inline argument is missing high register");
            hi = allocTemp();
            out_.emitMov(value.regHi, hi);
        }
        out_.emitMov(value.reg, r);
        return isWideScalar(value.type) ? Expr{r, hi, value.type} : Expr{r, value.type};
    }

    Expr makeVarExpr(const std::string& name) {
        if (InlineArg* arg = findInlineArg(name)) return makeInlineArgExpr(*arg);

        VarInfo v = findVarInfo(name);
        int addr = allocTemp();
        emitAddressForVar(v, addr);
        Expr e;
        e.type = v.type;
        e.isLValue = true;
        e.lvalue = LValue{addr, v.type, v.isArray, v.length,
                          v.isArray ? AddressMode::Word : scalarAddressMode(v.type, v.compactScalar, v.wordReserved),
                          v.isGlobal, v.globalAddr};
        return e;
    }

    uint32_t log2PowerOfTwo(uint32_t v) const {
        uint32_t n = 0;
        while (v > 1u) {
            v >>= 1;
            n++;
        }
        return n;
    }

    void emitNormalizeIntegerReg(int reg, const CType& target) {
        if (!isInteger(target)) return;
        if (target.isBool) {
            out_.emitMovI(REG_SCRATCH, intMask(target));
            out_.emitBin(OP_AND, reg, REG_SCRATCH, reg);
            Expr e{reg, makeType(TypeKind::UInt)};
            e = emitTruthy(e);
            if (e.reg != reg) {
                out_.emitMov(e.reg, reg);
                freeExpr(e);
            }
            return;
        }
        if (target.bits >= 32) return;
        if (target.kind == TypeKind::UInt) {
            out_.emitMovI(REG_SCRATCH, intMask(target));
            out_.emitBin(OP_AND, reg, REG_SCRATCH, reg);
        } else {
            out_.emitMovI(REG_SCRATCH, 32u - target.bits);
            out_.emitBin(OP_SHL, reg, REG_SCRATCH, reg);
            out_.emitBin(OP_SSHR, reg, REG_SCRATCH, reg);
        }
    }

    void emitWideAddRegs(int lo, int hi, int addLo, int addHi) {
        int oldLow = allocTemp();
        int carry = allocTemp();
        out_.emitMov(lo, oldLow);
        out_.emitBin(OP_ADD, lo, addLo, lo);
        out_.emitCmpRaw(makeType(TypeKind::UInt), lo, oldLow);
        out_.emitFlagToBool(CMP_LT, carry);
        out_.emitBin(OP_ADD, hi, addHi, hi);
        out_.emitBin(OP_ADD, hi, carry, hi);
        freeTemp(carry);
        freeTemp(oldLow);
    }

    void emitWideAddSmall(int lo, int hi, uint32_t value) {
        int oldLow = allocTemp();
        int carry = allocTemp();
        out_.emitMov(lo, oldLow);
        out_.emitMovI(REG_SCRATCH, value);
        out_.emitBin(OP_ADD, lo, REG_SCRATCH, lo);
        out_.emitCmpRaw(makeType(TypeKind::UInt), lo, oldLow);
        out_.emitFlagToBool(CMP_LT, carry);
        out_.emitBin(OP_ADD, hi, carry, hi);
        freeTemp(carry);
        freeTemp(oldLow);
    }

    void emitWideSubRegs(int lo, int hi, int subLo, int subHi) {
        int borrow = allocTemp();
        out_.emitCmpRaw(makeType(TypeKind::UInt), lo, subLo);
        out_.emitFlagToBool(CMP_LT, borrow);
        out_.emitBin(OP_SUB, lo, subLo, lo);
        out_.emitBin(OP_SUB, hi, subHi, hi);
        out_.emitBin(OP_SUB, hi, borrow, hi);
        freeTemp(borrow);
    }

    void emitWideShiftLeftOne(int lo, int hi) {
        int carry = allocTemp();
        out_.emitMovI(REG_SCRATCH, 31u);
        out_.emitBin(OP_USHR, lo, REG_SCRATCH, carry);
        out_.emitMovI(REG_SCRATCH, 1u);
        out_.emitBin(OP_SHL, lo, REG_SCRATCH, lo);
        out_.emitBin(OP_SHL, hi, REG_SCRATCH, hi);
        out_.emitBin(OP_OR, hi, carry, hi);
        freeTemp(carry);
    }

    void emitWideShiftRightOne(int lo, int hi, bool arithmetic) {
        int carry = allocTemp();
        out_.emitMovI(REG_SCRATCH, 31u);
        out_.emitBin(OP_SHL, hi, REG_SCRATCH, carry);
        out_.emitMovI(REG_SCRATCH, 1u);
        out_.emitBin(OP_USHR, lo, REG_SCRATCH, lo);
        out_.emitBin(arithmetic ? OP_SSHR : OP_USHR, hi, REG_SCRATCH, hi);
        out_.emitBin(OP_OR, lo, carry, lo);
        freeTemp(carry);
    }

    void emitWideNegateInPlace(int lo, int hi) {
        out_.emitUnary(OP_NOT, lo, lo);
        out_.emitUnary(OP_NOT, hi, hi);
        emitWideAddSmall(lo, hi, 1u);
    }

    void emitWideNegateIf(int lo, int hi, int condReg) {
        std::string skip = newLabel("wide_neg_skip");
        out_.emitJmpZ(condReg, skip);
        emitWideNegateInPlace(lo, hi);
        out_.markLabel(skip);
    }

    void emitWideSignBitBool(int hi, int dst) {
        out_.emitMovI(REG_SCRATCH, 31u);
        out_.emitBin(OP_USHR, hi, REG_SCRATCH, dst);
    }

    void emitWideUnsignedGeBool(int aLo, int aHi, int bLo, int bHi, int dst) {
        int highEq = allocTemp();
        int lowGe = allocTemp();
        out_.emitCmpRaw(makeType(TypeKind::UInt), aHi, bHi);
        out_.emitFlagToBool(CMP_GT, dst);
        out_.emitFlagToBool(CMP_EQ, highEq);
        out_.emitCmpRaw(makeType(TypeKind::UInt), aLo, bLo);
        out_.emitFlagToBool(CMP_GE, lowGe);
        out_.emitBin(OP_AND, lowGe, highEq, lowGe);
        out_.emitBin(OP_OR, dst, lowGe, dst);
        freeTemp(lowGe);
        freeTemp(highEq);
    }

    Expr emitWideMultiply(Expr lhs, Expr rhs, const CType& resultType) {
        int resLo = allocTemp();
        int resHi = allocTemp();
        int cond = allocTemp();
        int bit = allocTemp();
        out_.emitMovI(resLo, 0u);
        out_.emitMovI(resHi, 0u);

        std::string loop = newLabel("wide_mul_loop");
        std::string skipAdd = newLabel("wide_mul_skip_add");
        std::string done = newLabel("wide_mul_done");
        out_.markLabel(loop);
        out_.emitBin(OP_OR, rhs.reg, rhs.regHi, cond);
        out_.emitJmpZ(cond, done);
        out_.emitMovI(REG_SCRATCH, 1u);
        out_.emitBin(OP_AND, rhs.reg, REG_SCRATCH, bit);
        out_.emitJmpZ(bit, skipAdd);
        emitWideAddRegs(resLo, resHi, lhs.reg, lhs.regHi);
        out_.markLabel(skipAdd);
        emitWideShiftLeftOne(lhs.reg, lhs.regHi);
        emitWideShiftRightOne(rhs.reg, rhs.regHi, false);
        out_.emitJmp(loop);
        out_.markLabel(done);

        freeTemp(bit);
        freeTemp(cond);
        freeExpr(lhs);
        freeExpr(rhs);
        return Expr{resLo, resHi, resultType};
    }

    Expr emitWideUnsignedDivMod(Expr lhs, Expr rhs, const CType& resultType, bool wantMod) {
        int qLo = allocTemp();
        int qHi = allocTemp();
        int rLo = allocTemp();
        int rHi = allocTemp();
        int count = allocTemp();
        int bit = allocTemp();
        int ge = allocTemp();
        int nonzero = allocTemp();
        out_.emitMovI(qLo, 0u);
        out_.emitMovI(qHi, 0u);
        out_.emitMovI(rLo, 0u);
        out_.emitMovI(rHi, 0u);

        std::string loop = newLabel("wide_div_loop");
        std::string noSub = newLabel("wide_div_no_sub");
        std::string done = newLabel("wide_div_done");
        out_.emitBin(OP_OR, rhs.reg, rhs.regHi, nonzero);
        out_.emitJmpZ(nonzero, done);
        out_.emitMovI(count, 64u);
        out_.markLabel(loop);

        emitWideShiftLeftOne(rLo, rHi);
        out_.emitMovI(REG_SCRATCH, 31u);
        out_.emitBin(OP_USHR, lhs.regHi, REG_SCRATCH, bit);
        out_.emitBin(OP_OR, rLo, bit, rLo);
        emitWideShiftLeftOne(lhs.reg, lhs.regHi);
        emitWideShiftLeftOne(qLo, qHi);

        emitWideUnsignedGeBool(rLo, rHi, rhs.reg, rhs.regHi, ge);
        out_.emitJmpZ(ge, noSub);
        emitWideSubRegs(rLo, rHi, rhs.reg, rhs.regHi);
        out_.emitMovI(REG_SCRATCH, 1u);
        out_.emitBin(OP_OR, qLo, REG_SCRATCH, qLo);
        out_.markLabel(noSub);

        out_.emitDec(count);
        out_.emitJmpNZ(count, loop);
        out_.markLabel(done);

        freeTemp(nonzero);
        freeTemp(ge);
        freeTemp(bit);
        freeTemp(count);
        freeExpr(lhs);
        freeExpr(rhs);
        if (wantMod) {
            freeTemp(qLo);
            freeTemp(qHi);
            return Expr{rLo, rHi, resultType};
        }
        freeTemp(rLo);
        freeTemp(rHi);
        return Expr{qLo, qHi, resultType};
    }

    Expr emitWideDivModRuntime(Expr lhs, Expr rhs, const CType& resultType, bool wantMod) {
        if (resultType.kind == TypeKind::UInt) {
            return emitWideUnsignedDivMod(lhs, rhs, resultType, wantMod);
        }

        int lhsNeg = allocTemp();
        int rhsNeg = allocTemp();
        int resultNeg = allocTemp();
        emitWideSignBitBool(lhs.regHi, lhsNeg);
        emitWideSignBitBool(rhs.regHi, rhsNeg);
        emitWideNegateIf(lhs.reg, lhs.regHi, lhsNeg);
        emitWideNegateIf(rhs.reg, rhs.regHi, rhsNeg);
        out_.emitBin(OP_XOR, lhsNeg, rhsNeg, resultNeg);

        Expr result = emitWideUnsignedDivMod(lhs, rhs, resultType, wantMod);
        emitWideNegateIf(result.reg, result.regHi, wantMod ? lhsNeg : resultNeg);
        freeTemp(resultNeg);
        freeTemp(rhsNeg);
        freeTemp(lhsNeg);
        return result;
    }

    Expr emitWideShiftRuntime(Expr lhs, Expr rhs, bool left) {
        rhs = ensureRValue(rhs);
        out_.emitMovI(REG_SCRATCH, 63u);
        out_.emitBin(OP_AND, rhs.reg, REG_SCRATCH, rhs.reg);
        std::string loop = newLabel("wide_shift_loop");
        std::string done = newLabel("wide_shift_done");
        out_.markLabel(loop);
        out_.emitJmpZ(rhs.reg, done);
        if (left) emitWideShiftLeftOne(lhs.reg, lhs.regHi);
        else emitWideShiftRightOne(lhs.reg, lhs.regHi, lhs.type.kind == TypeKind::Int);
        out_.emitDec(rhs.reg);
        out_.emitJmp(loop);
        out_.markLabel(done);
        freeExpr(rhs);
        return lhs;
    }

    int emitPackedWordAddress(const LValue& lv) {
        int wordAddr = allocTemp();
        if (lv.mode == AddressMode::PackedWord0) {
            out_.emitMov(lv.addrReg, wordAddr);
            return wordAddr;
        }
        uint32_t elems = packedElementsPerWord(lv.type);
        out_.emitMovI(REG_SCRATCH, log2PowerOfTwo(elems));
        out_.emitBin(OP_USHR, lv.addrReg, REG_SCRATCH, wordAddr);
        return wordAddr;
    }

    int emitPackedShift(const LValue& lv) {
        uint32_t bits = storageBits(lv.type);
        uint32_t elems = packedElementsPerWord(lv.type);
        int shift = allocTemp();
        if (lv.mode == AddressMode::PackedWord0) {
            out_.emitMovI(shift, 32u - bits);
            return shift;
        }

        out_.emitMovI(REG_SCRATCH, elems - 1u);
        out_.emitBin(OP_AND, lv.addrReg, REG_SCRATCH, shift);
        out_.emitMovI(REG_SCRATCH, elems - 1u);
        out_.emitBin(OP_SUB, REG_SCRATCH, shift, shift);
        out_.emitMovI(REG_SCRATCH, log2PowerOfTwo(bits));
        out_.emitBin(OP_SHL, shift, REG_SCRATCH, shift);
        return shift;
    }

    void emitLoadPacked(const LValue& lv, int dstReg) {
        int wordAddr = emitPackedWordAddress(lv);
        int shift = emitPackedShift(lv);
        out_.emitLoadI(dstReg, wordAddr);
        out_.emitBin(OP_USHR, dstReg, shift, dstReg);
        emitNormalizeIntegerReg(dstReg, lv.type);
        freeTemp(shift);
        freeTemp(wordAddr);
    }

    void emitStorePacked(const LValue& lv, int valueReg) {
        int wordAddr = emitPackedWordAddress(lv);
        int shift = emitPackedShift(lv);
        int valueBits = allocTemp();
        int mask = allocTemp();
        int word = allocTemp();

        out_.emitMov(valueReg, valueBits);
        out_.emitMovI(REG_SCRATCH, intMask(lv.type));
        out_.emitBin(OP_AND, valueBits, REG_SCRATCH, valueBits);
        out_.emitBin(OP_SHL, valueBits, shift, valueBits);

        out_.emitMovI(mask, intMask(lv.type));
        out_.emitBin(OP_SHL, mask, shift, mask);
        out_.emitUnary(OP_NOT, mask, mask);

        out_.emitLoadI(word, wordAddr);
        out_.emitBin(OP_AND, word, mask, word);
        out_.emitBin(OP_OR, word, valueBits, word);
        out_.emitStoreI(wordAddr, word);

        freeTemp(word);
        freeTemp(mask);
        freeTemp(valueBits);
        freeTemp(shift);
        freeTemp(wordAddr);
    }

    void emitLValueAddressToByteAddress(const LValue& lv, int reg) {
        if (lv.mode == AddressMode::ByteArray) return;
        if (lv.mode == AddressMode::PackedIndex) {
            uint32_t bytes = typeSizeBytes(lv.type);
            if (bytes > 1u) {
                out_.emitMovI(REG_SCRATCH, log2PowerOfTwo(bytes));
                out_.emitBin(OP_SHL, reg, REG_SCRATCH, reg);
            }
            return;
        }
        out_.emitMovI(REG_SCRATCH, 2u);
        out_.emitBin(OP_SHL, reg, REG_SCRATCH, reg);
        if (lv.mode == AddressMode::WordSmall) {
            out_.emitMovI(REG_SCRATCH, 4u - typeSizeBytes(lv.type));
            out_.emitBin(OP_ADD, reg, REG_SCRATCH, reg);
        }
    }

    LValue lvalueFromBytePointer(int reg, const CType& type) {
        if (isPackedElementType(type)) {
            uint32_t bytes = typeSizeBytes(type);
            if (bytes > 1u) {
                out_.emitMovI(REG_SCRATCH, log2PowerOfTwo(bytes));
                out_.emitBin(OP_USHR, reg, REG_SCRATCH, reg);
            }
            return LValue{reg, type, false, 1, AddressMode::PackedIndex};
        }
        out_.emitMovI(REG_SCRATCH, 2u);
        out_.emitBin(OP_USHR, reg, REG_SCRATCH, reg);
        return LValue{reg, type, false, 1, AddressMode::Word};
    }

    void emitAddressPlusOffset(int baseReg, uint32_t offset, int dstReg) {
        out_.emitMov(baseReg, dstReg);
        if (offset != 0) {
            out_.emitMovI(REG_SCRATCH, offset);
            out_.emitBin(OP_ADD, dstReg, REG_SCRATCH, dstReg);
        }
    }

    void emitCopyWords(int dstBaseReg, int srcBaseReg, uint32_t slots) {
        int srcAddr = allocTemp();
        int dstAddr = allocTemp();
        int word = allocTemp();
        for (uint32_t i = 0; i < slots; ++i) {
            emitAddressPlusOffset(srcBaseReg, i, srcAddr);
            out_.emitLoadI(word, srcAddr);
            emitAddressPlusOffset(dstBaseReg, i, dstAddr);
            out_.emitStoreI(dstAddr, word);
        }
        freeTemp(word);
        freeTemp(dstAddr);
        freeTemp(srcAddr);
    }

    void emitZeroWordsAtAddress(int dstBaseReg, uint32_t slots) {
        int zero = allocTemp();
        int dstAddr = allocTemp();
        out_.emitMovI(zero, 0u);
        for (uint32_t i = 0; i < slots; ++i) {
            emitAddressPlusOffset(dstBaseReg, i, dstAddr);
            out_.emitStoreI(dstAddr, zero);
        }
        freeTemp(dstAddr);
        freeTemp(zero);
    }

    int emitHiddenReturnAddress() {
        if (!currentHasHiddenReturn_) error(cur(), "internal error: no hidden aggregate return address");
        int slotAddr = allocTemp();
        int dstAddr = allocTemp();
        emitAddressForFrameOffset(currentHiddenReturnOffset_, slotAddr);
        out_.emitLoadI(dstAddr, slotAddr);
        freeTemp(slotAddr);
        return dstAddr;
    }

    Expr requireAggregateExpr(Expr e, const CType& target) {
        if (!isAggregate(e.type) || !sameType(e.type, target)) {
            error(cur(), "cannot convert " + typeName(e.type) + " to " + typeName(target));
        }
        if (!e.isLValue || e.lvalue.isArray) {
            error(cur(), "aggregate value is not addressable");
        }
        return e;
    }

    Expr emitLoadFromLValue(const LValue& lv, int dstReg = -1) {
        if (lv.isArray) error(cur(), "array value used where scalar was required");
        if (isAggregate(lv.type)) error(cur(), "aggregate value used where scalar was required; access a field instead");
        int r = (dstReg >= 0) ? dstReg : allocTemp();
        if (lv.mode == AddressMode::BitField) {
            out_.emitLoadI(r, lv.addrReg);
            if (lv.bitOffset != 0) {
                out_.emitMovI(REG_SCRATCH, lv.bitOffset);
                out_.emitBin(OP_USHR, r, REG_SCRATCH, r);
            }
            uint32_t mask = lv.bitWidth == 32 ? 0xFFFFFFFFu : ((1u << lv.bitWidth) - 1u);
            out_.emitMovI(REG_SCRATCH, mask);
            out_.emitBin(OP_AND, r, REG_SCRATCH, r);
            if (lv.type.kind == TypeKind::Int && lv.bitWidth < 32) {
                out_.emitMovI(REG_SCRATCH, 32u - lv.bitWidth);
                out_.emitBin(OP_SHL, r, REG_SCRATCH, r);
                out_.emitBin(OP_SSHR, r, REG_SCRATCH, r);
            }
            return Expr{r, lv.type};
        }
        if (lv.mode == AddressMode::Word || lv.mode == AddressMode::WordSmall) {
            if (isWideScalar(lv.type)) {
                int hi = allocTemp();
                if (optimizationLevel_ >= 2 && lv.hasAbsoluteAddr) {
                    out_.emitLoadAbs(hi, lv.absoluteAddr);
                    out_.emitLoadAbs(r, lv.absoluteAddr + 1u);
                } else {
                    out_.emitLoadI(hi, lv.addrReg);
                    int loAddr = allocTemp();
                    out_.emitMov(lv.addrReg, loAddr);
                    out_.emitMovI(REG_SCRATCH, 1u);
                    out_.emitBin(OP_ADD, loAddr, REG_SCRATCH, loAddr);
                    out_.emitLoadI(r, loAddr);
                    freeTemp(loAddr);
                }
                return Expr{r, hi, lv.type};
            }
            if (optimizationLevel_ >= 2 && lv.hasAbsoluteAddr) out_.emitLoadAbs(r, lv.absoluteAddr);
            else out_.emitLoadI(r, lv.addrReg);
            if (lv.mode == AddressMode::WordSmall) emitNormalizeIntegerReg(r, lv.type);
        }
        else emitLoadPacked(lv, r);
        return Expr{r, lv.type};
    }

    Expr ensureRValue(Expr e) {
        if (!e.isLValue) return materializeConst(e);
        LValue lv = e.lvalue;
        e.isLValue = false;
        if (lv.isArray) {
            e.reg = lv.addrReg;
            emitLValueAddressToByteAddress(lv, e.reg);
            e.type = makePointer(lv.type);
            return e;
        }
        if (isAggregate(lv.type)) {
            error(cur(), "aggregate value used where scalar was required; access a field instead");
        }
        Expr loaded = emitLoadFromLValue(lv);
        freeLValue(lv);
        return loaded;
    }

    Expr emitStoreLValue(const LValue& lv, Expr value) {
        if (lv.isArray) error(cur(), "cannot assign to an array");
        if (isAggregate(lv.type)) {
            value = requireAggregateExpr(value, lv.type);
            emitCopyWords(lv.addrReg, value.lvalue.addrReg, typeSize(lv.type));
            return value;
        }
        if (value.isLValue && value.lvalue.isArray) value = ensureRValue(value);
        value = convertExpr(value, lv.type);
        value = ensureRValue(value);
        if (lv.mode == AddressMode::BitField) {
            uint32_t valueMask = lv.bitWidth == 32 ? 0xFFFFFFFFu : ((1u << lv.bitWidth) - 1u);
            int oldWord = allocTemp();
            int inserted = allocTemp();
            out_.emitLoadI(oldWord, lv.addrReg);
            out_.emitMov(value.reg, inserted);
            out_.emitMovI(REG_SCRATCH, valueMask);
            out_.emitBin(OP_AND, inserted, REG_SCRATCH, inserted);
            if (lv.bitOffset != 0) {
                out_.emitMovI(REG_SCRATCH, lv.bitOffset);
                out_.emitBin(OP_SHL, inserted, REG_SCRATCH, inserted);
            }
            uint32_t fieldMask = valueMask << lv.bitOffset;
            out_.emitMovI(REG_SCRATCH, ~fieldMask);
            out_.emitBin(OP_AND, oldWord, REG_SCRATCH, oldWord);
            out_.emitBin(OP_OR, oldWord, inserted, oldWord);
            out_.emitStoreI(lv.addrReg, oldWord);
            freeTemp(inserted);
            freeTemp(oldWord);
            return value;
        }
        if (lv.mode == AddressMode::Word || lv.mode == AddressMode::WordSmall) {
            if (isWideScalar(lv.type)) {
                if (value.regHi < 0) error(cur(), "internal error: 64-bit value is missing high word");
                if (optimizationLevel_ >= 2 && lv.hasAbsoluteAddr) {
                    out_.emitStoreAbs(value.regHi, lv.absoluteAddr);
                    out_.emitStoreAbs(value.reg, lv.absoluteAddr + 1u);
                } else {
                    out_.emitStoreI(lv.addrReg, value.regHi);
                    int loAddr = allocTemp();
                    out_.emitMov(lv.addrReg, loAddr);
                    out_.emitMovI(REG_SCRATCH, 1u);
                    out_.emitBin(OP_ADD, loAddr, REG_SCRATCH, loAddr);
                    out_.emitStoreI(loAddr, value.reg);
                    freeTemp(loAddr);
                }
                return value;
            }
            if (lv.mode == AddressMode::WordSmall) emitNormalizeIntegerReg(value.reg, lv.type);
            if (optimizationLevel_ >= 2 && lv.hasAbsoluteAddr) out_.emitStoreAbs(value.reg, lv.absoluteAddr);
            else out_.emitStoreI(lv.addrReg, value.reg);
        }
        else emitStorePacked(lv, value.reg);
        return value;
    }

    Expr emitLoadVar(const std::string& name, int dstReg = -1) {
        Expr e = makeVarExpr(name);
        Expr r = emitLoadFromLValue(e.lvalue, dstReg);
        freeLValue(e.lvalue);
        return r;
    }

    void emitStoreVar(const std::string& name, Expr value) {
        Expr e = makeVarExpr(name);
        Expr stored = emitStoreLValue(e.lvalue, value);
        freeLValue(e.lvalue);
        freeExpr(stored);
    }

    uint32_t emitPushArgument(Expr& arg) {
        if (arg.isLValue && arg.lvalue.isArray) arg = ensureRValue(arg);
        if (isAggregate(arg.type)) {
            arg = requireAggregateExpr(arg, arg.type);
            uint32_t slots = typeSize(arg.type);
            int word = allocTemp();
            int addr = allocTemp();
            for (uint32_t i = 0; i < slots; ++i) {
                emitAddressPlusOffset(arg.lvalue.addrReg, i, addr);
                out_.emitLoadI(word, addr);
                out_.emitPush(word);
            }
            freeTemp(addr);
            freeTemp(word);
            return slots;
        }

        arg = ensureRValue(arg);
        if (isWideScalar(arg.type)) {
            if (arg.regHi < 0) error(cur(), "internal error: 64-bit argument is missing high word");
            out_.emitPush(arg.regHi);
            out_.emitPush(arg.reg);
            return 2;
        }
        out_.emitPush(arg.reg);
        return 1;
    }

    void emitZeroSlots(uint32_t frameOffset, uint32_t slots) {
        int zero = allocTemp();
        out_.emitMovI(zero, 0u);
        for (uint32_t i = 0; i < slots; ++i) {
            int addr = allocTemp();
            emitAddressForFrameOffset(frameOffset + i, addr);
            out_.emitStoreI(addr, zero);
            freeTemp(addr);
        }
        freeTemp(zero);
    }

    LValue makeArrayElementLValue(const LValue& array, uint32_t index) {
        if (!array.isArray) error(cur(), "internal error: array element requested from scalar lvalue");
        const CType& elemType = array.type;
        int addr = allocTemp();
        if (array.mode == AddressMode::ByteArray || isArrayType(elemType)) {
            out_.emitMov(array.addrReg, addr);
            if (array.mode != AddressMode::ByteArray) {
                out_.emitMovI(REG_SCRATCH, 2u);
                out_.emitBin(OP_SHL, addr, REG_SCRATCH, addr);
            }
            uint32_t elemBytes = typeSizeBytes(elemType);
            if (index != 0) {
                if (elemBytes != 0 && index > std::numeric_limits<uint32_t>::max() / elemBytes) {
                    error(cur(), "array element address overflow");
                }
                out_.emitMovI(REG_SCRATCH, index * elemBytes);
                out_.emitBin(OP_ADD, addr, REG_SCRATCH, addr);
            }
            if (isArrayType(elemType)) {
                if (!elemType.pointee) error(cur(), "invalid nested array type");
                return LValue{addr, *elemType.pointee, true, elemType.arrayLength, AddressMode::ByteArray};
            }
            return lvalueFromBytePointer(addr, elemType);
        }
        if (isPackedElementType(elemType)) {
            uint32_t elems = packedElementsPerWord(elemType);
            out_.emitMov(array.addrReg, addr);
            out_.emitMovI(REG_SCRATCH, elems);
            out_.emitBin(OP_MUL, addr, REG_SCRATCH, addr);
            if (index != 0) {
                out_.emitMovI(REG_SCRATCH, index);
                out_.emitBin(OP_ADD, addr, REG_SCRATCH, addr);
            }
            return LValue{addr, elemType, false, 1, AddressMode::PackedIndex};
        }

        uint32_t elemSlots = typeSize(elemType);
        if (elemSlots != 0 && index > std::numeric_limits<uint32_t>::max() / elemSlots) {
            error(cur(), "array element address overflow");
        }
        emitAddressPlusOffset(array.addrReg, index * elemSlots, addr);
        if (isArrayType(elemType)) {
            if (!elemType.pointee) error(cur(), "invalid nested array type");
            return LValue{addr, *elemType.pointee, true, elemType.arrayLength, AddressMode::ByteArray};
        }
        return LValue{addr, elemType, false, 1, scalarAddressMode(elemType)};
    }

    LValue makeFieldLValue(const LValue& base, const FieldInfo& field) {
        int addr = allocTemp();
        emitAddressPlusOffset(base.addrReg, field.offset, addr);
        if (field.compactScalar) {
            out_.emitMovI(REG_SCRATCH, packedElementsPerWord(field.type));
            out_.emitBin(OP_MUL, addr, REG_SCRATCH, addr);
            uint32_t lane = field.byteOffset / typeSizeBytes(field.type);
            if (lane != 0) {
                out_.emitMovI(REG_SCRATCH, lane);
                out_.emitBin(OP_ADD, addr, REG_SCRATCH, addr);
            }
        }
        bool hasAbs = base.hasAbsoluteAddr;
        uint32_t abs = base.absoluteAddr + field.offset;
        AddressMode mode = field.isBitField ? AddressMode::BitField
            : (field.isArray ? AddressMode::Word : scalarAddressMode(field.type, field.compactScalar, field.wordReserved));
        LValue result{addr, field.type, field.isArray, field.length, mode, hasAbs, abs};
        result.bitOffset = field.bitOffset;
        result.bitWidth = field.bitWidth;
        return result;
    }

    void storeInitializerValue(const LValue& target, Expr value) {
        Expr stored = emitStoreLValue(target, value);
        freeExpr(stored);
    }

    void parseRuntimeScalarInitializer(const LValue& target) {
        bool braced = match("{");
        Expr value = parseExpressionNoComma();
        storeInitializerValue(target, value);
        if (braced) {
            if (match(",")) {
                if (!match("}")) error(cur(), "scalar initializer has too many values");
            } else {
                expect("}");
            }
        }
    }

    void parseRuntimeStringArrayInitializer(const LValue& target) {
        std::string value = expectCharArrayStringInitializer(target.type, target.length);
        for (uint32_t index = 0; index < value.size(); ++index) {
            LValue elem = makeArrayElementLValue(target, index);
            int r = allocTemp();
            out_.emitMovI(r, static_cast<unsigned char>(value[index]));
            storeInitializerValue(elem, Expr{r, makeCharType()});
            freeTemp(elem.addrReg);
        }
    }

    void parseRuntimeArrayInitializer(const LValue& target) {
        if (cur().kind == TokKind::String) {
            parseRuntimeStringArrayInitializer(target);
            return;
        }

        expect("{");
        uint32_t index = 0;
        if (match("}")) return;
        for (;;) {
            if (index >= target.length) error(cur(), "array initializer has more elements than declared length");
            LValue elem = makeArrayElementLValue(target, index);
            parseRuntimeInitializerToLValue(elem);
            freeTemp(elem.addrReg);
            index++;

            if (match("}")) return;
            expect(",");
            if (match("}")) return;
        }
    }

    void parseRuntimeAggregateInitializer(const LValue& target) {
        if (cur().text != "{") {
            Expr value = parseExpressionNoComma();
            storeInitializerValue(target, value);
            return;
        }

        const AggregateInfo& ag = findAggregate(target.type);
        expect("{");
        if (match("}")) return;
        uint32_t fieldIndex = 0;
        uint32_t initializedFields = 0;
        for (;;) {
            const FieldInfo* field = nullptr;
            if (match(".")) {
                Token fieldToken = cur();
                std::string fieldName = expectIdent();
                auto found = ag.fieldByName.find(fieldName);
                if (found == ag.fieldByName.end()) error(fieldToken, "unknown designated field: " + fieldName);
                fieldIndex = static_cast<uint32_t>(found->second + 1u);
                field = &ag.fields[found->second];
                expect("=");
            } else {
                if (fieldIndex >= ag.fields.size()) error(cur(), "aggregate initializer has too many fields");
                field = &ag.fields[fieldIndex++];
            }
            if (ag.isUnion && initializedFields != 0) error(cur(), "union initializer has too many fields");
            ++initializedFields;
            LValue fieldLv = makeFieldLValue(target, *field);
            parseRuntimeInitializerToLValue(fieldLv);
            freeTemp(fieldLv.addrReg);

            if (match("}")) return;
            expect(",");
            if (match("}")) return;
        }
    }

    void parseRuntimeInitializerToLValue(const LValue& target) {
        if (target.isArray) {
            parseRuntimeArrayInitializer(target);
            return;
        }
        if (isAggregate(target.type)) {
            parseRuntimeAggregateInitializer(target);
            return;
        }
        parseRuntimeScalarInitializer(target);
    }

    void parseLocalInitializerAt(uint32_t frameOffset, const CType& type, bool isArray, uint32_t length) {
        int addr = allocTemp();
        emitAddressForFrameOffset(static_cast<int32_t>(frameOffset), addr);
        LValue target{addr, type, isArray, length, isArray ? AddressMode::Word : scalarAddressMode(type)};
        parseRuntimeInitializerToLValue(target);
        freeTemp(addr);
    }

    Expr emitInternalRawCall(const std::string& name, std::vector<Expr> args, const CType& retType) {
        std::set<int> argRegs;
        for (Expr& arg : args) {
            arg = ensureRValue(arg);
            if (arg.reg >= 0) argRegs.insert(arg.reg);
            if (arg.regHi >= 0) argRegs.insert(arg.regHi);
        }

        std::vector<int> saved;
        for (int r : liveTempRegs()) {
            if (!argRegs.count(r)) saved.push_back(r);
        }

        for (int r : saved) out_.emitPush(r);
        uint32_t argWords = 0;
        for (Expr arg : args) {
            if (isWideScalar(arg.type)) {
                if (arg.regHi < 0) error(cur(), "internal error: 64-bit argument is missing high word");
                out_.emitPush(arg.regHi);
                out_.emitPush(arg.reg);
                argWords += 2;
            } else if (isPackedElementType(arg.type)) {
                int packed = allocTemp();
                out_.emitMov(arg.reg, packed);
                out_.emitMovI(REG_SCRATCH, 32u - storageBits(arg.type));
                out_.emitBin(OP_SHL, packed, REG_SCRATCH, packed);
                out_.emitPush(packed);
                freeTemp(packed);
                argWords += 1;
            } else {
                out_.emitPush(arg.reg);
                argWords += 1;
            }
        }
        for (Expr arg : args) freeExpr(arg);

        if (!currentFunction_.empty()) {
            uint32_t transient = static_cast<uint32_t>(saved.size()) + argWords;
            callSites_.push_back(CallSiteInfo{currentFunction_, name, transient});
        }
        out_.emitCall(functionLabel(name));
        if (argWords != 0) {
            out_.emitMovI(REG_SCRATCH, argWords);
            out_.emitBin(OP_SUB, REG_SP, REG_SCRATCH, REG_SP);
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            out_.emitPop(*it);
        }

        if (isVoidType(retType)) return Expr{-1, retType};
        int result = allocTemp();
        if (isWideScalar(retType)) {
            int resultHi = allocTemp();
            out_.emitMov(REG_RET_HI, resultHi);
            out_.emitMov(REG_RET, result);
            return Expr{result, resultHi, retType};
        }
        out_.emitMov(REG_RET, result);
        return Expr{result, retType};
    }

    Expr convertExpr(Expr e, const CType& to) {
        if (e.isLValue && e.lvalue.isArray) e = ensureRValue(e);
        if (isPlainConst(e)) {
            if (sameType(e.type, to)) return e;
            if (isVoidType(to) || isVoidType(e.type)) error(cur(), "invalid conversion involving void");
            if (isAggregate(to) || isAggregate(e.type)) error(cur(), "invalid aggregate conversion");
            uint64_t raw64 = constAsU64(e);
            uint32_t raw = e.constValue;
            if (to.isBool) return makeConstExpr(constTruthyValue(e) ? 1u : 0u, to);
            if (isPointer(to)) {
                if (isPointer(e.type) || isInteger(e.type)) return makeConstExpr(raw, to);
                error(cur(), "cannot convert " + typeName(e.type) + " to " + typeName(to));
            }
            if (isPointer(e.type)) {
                if (isInteger(to)) {
                    if (isWideInteger(to)) return makeConstExpr64(raw, to);
                    return makeConstExpr(truncateConstToType(raw, to), to);
                }
                error(cur(), "cannot convert pointer to " + typeName(to));
            }
            if (to.kind == TypeKind::Double) {
                double d = 0.0;
                if (e.type.kind == TypeKind::Float) {
                    d = static_cast<double>(bitsToFloat(raw));
                } else if (isInteger(e.type)) {
                    if (e.type.kind == TypeKind::UInt) {
                        d = static_cast<double>(raw64);
                    } else if (isWideInteger(e.type)) {
                        d = static_cast<double>(constAsI64(e));
                    } else {
                        uint8_t bits = e.type.bits < 32 ? e.type.bits : 32;
                        uint64_t mask = bits == 64 ? 0xFFFFFFFFFFFFFFFFull : ((1ull << bits) - 1ull);
                        uint64_t value = raw64 & mask;
                        uint64_t signBit = 1ull << (bits - 1u);
                        if (value & signBit) value |= ~mask;
                        d = static_cast<double>(static_cast<int64_t>(value));
                    }
                } else {
                    error(cur(), "cannot convert " + typeName(e.type) + " to double");
                }
                return makeConstExpr64(doubleBits(d), to);
            }
            if (e.type.kind == TypeKind::Double) {
                double d = bitsToDouble(raw64);
                if (to.kind == TypeKind::Float) {
                    return makeConstExpr(floatBits(static_cast<float>(d)), to);
                }
                if (to.kind == TypeKind::UInt) {
                    uint64_t value = static_cast<uint64_t>(d);
                    value = truncateConst64ToType(value, to);
                    if (isWideInteger(to)) return makeConstExpr64(value, to);
                    return makeConstExpr(static_cast<uint32_t>(value), to);
                }
                if (to.kind == TypeKind::Int) {
                    int64_t value = static_cast<int64_t>(d);
                    uint64_t rawValue = truncateConst64ToType(static_cast<uint64_t>(value), to);
                    if (isWideInteger(to)) return makeConstExpr64(rawValue, to);
                    return makeConstExpr(static_cast<uint32_t>(rawValue), to);
                }
                error(cur(), "cannot convert double to " + typeName(to));
            }
            if (isInteger(e.type) && isInteger(to)) {
                uint64_t value = raw64;
                if (!isWideInteger(e.type) && e.type.kind == TypeKind::Int) {
                    uint8_t bits = e.type.bits < 32 ? e.type.bits : 32;
                    uint64_t signBit = 1ull << (bits - 1u);
                    uint64_t mask = bits == 64 ? 0xFFFFFFFFFFFFFFFFull : ((1ull << bits) - 1ull);
                    value &= mask;
                    if (value & signBit) value |= ~mask;
                }
                value = truncateConst64ToType(value, to);
                if (isWideInteger(to)) return makeConstExpr64(value, to);
                return makeConstExpr(static_cast<uint32_t>(value), to);
            }
            if (to.kind == TypeKind::Float && isInteger(e.type)) {
                float f = 0.0f;
                if (isWideInteger(e.type)) {
                    f = e.type.kind == TypeKind::UInt
                        ? static_cast<float>(raw64)
                        : static_cast<float>(constAsI64(e));
                } else {
                    f = e.type.kind == TypeKind::UInt
                        ? static_cast<float>(raw)
                        : static_cast<float>(static_cast<int32_t>(raw));
                }
                return makeConstExpr(floatBits(f), makeType(TypeKind::Float));
            }
            if (e.type.kind == TypeKind::Float && to.kind == TypeKind::UInt) {
                uint64_t value = static_cast<uint64_t>(bitsToFloat(raw));
                value = truncateConst64ToType(value, to);
                if (isWideInteger(to)) return makeConstExpr64(value, to);
                return makeConstExpr(static_cast<uint32_t>(value), to);
            }
            if (e.type.kind == TypeKind::Float && to.kind == TypeKind::Int) {
                int64_t value = static_cast<int64_t>(bitsToFloat(raw));
                uint64_t rawValue = truncateConst64ToType(static_cast<uint64_t>(value), to);
                if (isWideInteger(to)) return makeConstExpr64(rawValue, to);
                return makeConstExpr(static_cast<uint32_t>(rawValue), to);
            }
            error(cur(), "unsupported type conversion");
        }

        if (isAggregate(e.type) || isAggregate(to)) {
            if (!sameType(e.type, to)) error(cur(), "invalid aggregate conversion");
            return requireAggregateExpr(e, to);
        }

        e = ensureRValue(e);
        if (sameType(e.type, to)) return e;
        if (isVoidType(to) || isVoidType(e.type)) error(cur(), "invalid conversion involving void");
        if (isAggregate(to) || isAggregate(e.type)) error(cur(), "invalid aggregate conversion");
        if (to.isBool) {
            e = emitTruthy(e);
            e.type = to;
            return e;
        }
        if (isPointer(to)) {
            if (isPointer(e.type) || isInteger(e.type)) {
                if (isWideInteger(e.type)) {
                    freeTemp(e.regHi);
                    e.regHi = -1;
                }
                e.type = to;
                return e;
            }
            error(cur(), "cannot convert " + typeName(e.type) + " to " + typeName(to));
        }
        if (isPointer(e.type)) {
            if (isInteger(to)) {
                if (isWideInteger(to)) {
                    int hi = allocTemp();
                    out_.emitMovI(hi, 0u);
                    e.regHi = hi;
                }
                e.type = to;
                return e;
            }
            error(cur(), "cannot convert pointer to " + typeName(to));
        }
        if (to.kind == TypeKind::Double) {
            if (e.type.kind == TypeKind::Float) {
                return emitInternalRawCall("__vmcc_f32_to_d", {e}, to);
            }
            if (isInteger(e.type)) {
                if (isWideInteger(e.type)) {
                    return emitInternalRawCall(e.type.kind == TypeKind::UInt ? "__vmcc_u64_to_d" : "__vmcc_i64_to_d", {e}, to);
                }
                emitNormalizeIntegerReg(e.reg, e.type);
                return emitInternalRawCall(e.type.kind == TypeKind::UInt ? "__vmcc_u32_to_d" : "__vmcc_i32_to_d", {e}, to);
            }
            error(cur(), "cannot convert " + typeName(e.type) + " to double");
        }
        if (e.type.kind == TypeKind::Double) {
            if (to.kind == TypeKind::Float) {
                Expr r = emitInternalRawCall("__vmcc_d_to_f32", {e}, makeType(TypeKind::UInt));
                r.type = makeType(TypeKind::Float);
                return r;
            }
            if (to.kind == TypeKind::UInt) {
                Expr r = emitInternalRawCall(isWideInteger(to) ? "__vmcc_d_to_u64" : "__vmcc_d_to_u32", {e}, isWideInteger(to) ? makeIntType(64, true) : makeType(TypeKind::UInt));
                if (!isWideInteger(to)) emitNormalizeIntegerReg(r.reg, to);
                r.type = to;
                return r;
            }
            if (to.kind == TypeKind::Int) {
                Expr r = emitInternalRawCall(isWideInteger(to) ? "__vmcc_d_to_i64" : "__vmcc_d_to_i32", {e}, isWideInteger(to) ? makeIntType(64, false) : makeType(TypeKind::Int));
                if (!isWideInteger(to)) emitNormalizeIntegerReg(r.reg, to);
                r.type = to;
                return r;
            }
            error(cur(), "cannot convert double to " + typeName(to));
        }
        if (isInteger(e.type) && isInteger(to)) {
            if (isWideInteger(to)) {
                if (!isWideInteger(e.type)) {
                    emitNormalizeIntegerReg(e.reg, e.type);
                    int hi = allocTemp();
                    if (e.type.kind == TypeKind::UInt) {
                        out_.emitMovI(hi, 0u);
                    } else {
                        out_.emitMovI(REG_SCRATCH, 31u);
                        out_.emitBin(OP_SSHR, e.reg, REG_SCRATCH, hi);
                    }
                    e.regHi = hi;
                }
                e.type = to;
                return e;
            }
            if (isWideInteger(e.type)) {
                freeTemp(e.regHi);
                e.regHi = -1;
            }
            emitNormalizeIntegerReg(e.reg, to);
            e.type = to;
            return e;
        }
        if (to.kind == TypeKind::Float) {
            if (isWideInteger(e.type)) {
                Expr d = emitInternalRawCall(e.type.kind == TypeKind::UInt ? "__vmcc_u64_to_d" : "__vmcc_i64_to_d", {e}, makeType(TypeKind::Double));
                Expr r = emitInternalRawCall("__vmcc_d_to_f32", {d}, makeType(TypeKind::UInt));
                r.type = makeType(TypeKind::Float);
                return r;
            }
            out_.emitUnary(e.type.kind == TypeKind::UInt ? OP_UITOF : OP_SITOF, e.reg, e.reg);
            e.type = makeType(TypeKind::Float);
            return e;
        }
        if (e.type.kind == TypeKind::Float && to.kind == TypeKind::UInt) {
            if (isWideInteger(to)) {
                Expr d = emitInternalRawCall("__vmcc_f32_to_d", {e}, makeType(TypeKind::Double));
                return emitInternalRawCall("__vmcc_d_to_u64", {d}, to);
            }
            out_.emitUnary(OP_FTOUI, e.reg, e.reg);
            emitNormalizeIntegerReg(e.reg, to);
            e.type = to;
            return e;
        }
        if (e.type.kind == TypeKind::Float && to.kind == TypeKind::Int) {
            if (isWideInteger(to)) {
                Expr d = emitInternalRawCall("__vmcc_f32_to_d", {e}, makeType(TypeKind::Double));
                return emitInternalRawCall("__vmcc_d_to_i64", {d}, to);
            }
            out_.emitUnary(OP_FTOSI, e.reg, e.reg);
            emitNormalizeIntegerReg(e.reg, to);
            e.type = to;
            return e;
        }
        error(cur(), "unsupported type conversion");
    }

    Expr emitTruthy(Expr e) {
        if (isPlainConst(e)) {
            return makeConstExpr(constTruthyValue(e) ? 1u : 0u, makeType(TypeKind::Int));
        }
        e = ensureRValue(e);
        if (!isNumeric(e.type) && !isPointer(e.type)) error(cur(), "truth test requires numeric or pointer value");
        if (e.type.kind == TypeKind::Double) {
            Expr zero = makeConstExpr64(doubleBits(0.0), makeType(TypeKind::Double));
            Expr cmp = emitInternalRawCall("__vmcc_d_cmp", {e, zero}, makeType(TypeKind::Int));
            cmp = ensureRValue(cmp);
            out_.emitMovI(REG_SCRATCH, 0u);
            out_.emitCmpRaw(makeType(TypeKind::Int), cmp.reg, REG_SCRATCH);
            out_.emitFlagToBool(CMP_NE, cmp.reg);
            cmp.type = makeType(TypeKind::Int);
            return cmp;
        }
        if (isWideInteger(e.type)) {
            if (e.regHi < 0) error(cur(), "internal error: 64-bit truth test is missing high word");
            out_.emitBin(OP_OR, e.reg, e.regHi, e.reg);
            freeTemp(e.regHi);
            e.regHi = -1;
            e.type = makeType(TypeKind::UInt);
        }
        int z = allocTemp();
        if (e.type.kind == TypeKind::Float) out_.emitMovI(z, floatBits(0.0f));
        else out_.emitMovI(z, 0u);
        CType ct = isPointer(e.type) ? makeType(TypeKind::UInt) : e.type;
        out_.emitCmpRaw(ct, e.reg, z);
        out_.emitFlagToBool(CMP_NE, e.reg);
        freeTemp(z);
        e.type = makeType(TypeKind::Int);
        return e;
    }

    void emitCompareToBool(CmpOp cmp, Expr& lhs, Expr rhs) {
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            CType t;
            if (isPointer(lhs.type) || isPointer(rhs.type)) t = makeType(TypeKind::UInt);
            else t = commonArithmeticType(lhs.type, rhs.type);
            lhs = convertExpr(lhs, t);
            rhs = convertExpr(rhs, t);
            bool result = false;
            if (t.kind == TypeKind::Double) {
                double a = bitsToDouble(constAsU64(lhs));
                double b = bitsToDouble(constAsU64(rhs));
                if (cmp == CMP_EQ) result = a == b;
                else if (cmp == CMP_NE) result = a != b;
                else if (cmp == CMP_LT) result = a < b;
                else if (cmp == CMP_LE) result = a <= b;
                else if (cmp == CMP_GT) result = a > b;
                else if (cmp == CMP_GE) result = a >= b;
            } else if (isWideInteger(t)) {
                if (t.kind == TypeKind::UInt) {
                    uint64_t a = constAsU64(lhs);
                    uint64_t b = constAsU64(rhs);
                    if (cmp == CMP_EQ) result = a == b;
                    else if (cmp == CMP_NE) result = a != b;
                    else if (cmp == CMP_LT) result = a < b;
                    else if (cmp == CMP_LE) result = a <= b;
                    else if (cmp == CMP_GT) result = a > b;
                    else if (cmp == CMP_GE) result = a >= b;
                } else {
                    int64_t a = constAsI64(lhs);
                    int64_t b = constAsI64(rhs);
                    if (cmp == CMP_EQ) result = a == b;
                    else if (cmp == CMP_NE) result = a != b;
                    else if (cmp == CMP_LT) result = a < b;
                    else if (cmp == CMP_LE) result = a <= b;
                    else if (cmp == CMP_GT) result = a > b;
                    else if (cmp == CMP_GE) result = a >= b;
                }
            } else if (t.kind == TypeKind::Float) {
                float a = bitsToFloat(lhs.constValue);
                float b = bitsToFloat(rhs.constValue);
                if (cmp == CMP_EQ) result = a == b;
                else if (cmp == CMP_NE) result = a != b;
                else if (cmp == CMP_LT) result = a < b;
                else if (cmp == CMP_LE) result = a <= b;
                else if (cmp == CMP_GT) result = a > b;
                else if (cmp == CMP_GE) result = a >= b;
            } else if (t.kind == TypeKind::UInt || t.kind == TypeKind::Pointer) {
                uint32_t a = lhs.constValue;
                uint32_t b = rhs.constValue;
                if (cmp == CMP_EQ) result = a == b;
                else if (cmp == CMP_NE) result = a != b;
                else if (cmp == CMP_LT) result = a < b;
                else if (cmp == CMP_LE) result = a <= b;
                else if (cmp == CMP_GT) result = a > b;
                else if (cmp == CMP_GE) result = a >= b;
            } else {
                int32_t a = static_cast<int32_t>(lhs.constValue);
                int32_t b = static_cast<int32_t>(rhs.constValue);
                if (cmp == CMP_EQ) result = a == b;
                else if (cmp == CMP_NE) result = a != b;
                else if (cmp == CMP_LT) result = a < b;
                else if (cmp == CMP_LE) result = a <= b;
                else if (cmp == CMP_GT) result = a > b;
                else if (cmp == CMP_GE) result = a >= b;
            }
            lhs = makeConstExpr(result ? 1u : 0u, makeType(TypeKind::Int));
            return;
        }

        lhs = ensureRValue(lhs);
        rhs = ensureRValue(rhs);
        CType t;
        if (isPointer(lhs.type) || isPointer(rhs.type)) {
            if (!(isPointer(lhs.type) || isInteger(lhs.type)) || !(isPointer(rhs.type) || isInteger(rhs.type))) {
                error(cur(), "pointer comparisons require pointer or integer operands");
            }
            t = makeType(TypeKind::UInt);
        } else {
            t = commonArithmeticType(lhs.type, rhs.type);
        }
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, t);
        if (t.kind == TypeKind::Double) {
            Expr c = emitInternalRawCall("__vmcc_d_cmp", {lhs, rhs}, makeType(TypeKind::Int));
            c = ensureRValue(c);
            if (cmp == CMP_LE || cmp == CMP_GE) {
                int eq = allocTemp();
                int rawCmp = allocTemp();
                out_.emitMov(c.reg, rawCmp);
                uint32_t orderedRaw = (cmp == CMP_LE) ? 0xFFFFFFFFu : 1u;
                out_.emitMovI(REG_SCRATCH, orderedRaw);
                out_.emitCmpRaw(makeType(TypeKind::UInt), rawCmp, REG_SCRATCH);
                out_.emitFlagToBool(CMP_EQ, c.reg);
                out_.emitMovI(REG_SCRATCH, 0u);
                out_.emitCmpRaw(makeType(TypeKind::UInt), rawCmp, REG_SCRATCH);
                out_.emitFlagToBool(CMP_EQ, eq);
                out_.emitBin(OP_OR, c.reg, eq, c.reg);
                freeTemp(rawCmp);
                freeTemp(eq);
            } else {
                uint32_t raw = 0u;
                CmpOp resultCmp = CMP_EQ;
                if (cmp == CMP_EQ) raw = 0u;
                else if (cmp == CMP_NE) { raw = 0u; resultCmp = CMP_NE; }
                else if (cmp == CMP_LT) raw = 0xFFFFFFFFu;
                else if (cmp == CMP_GT) raw = 1u;
                out_.emitMovI(REG_SCRATCH, raw);
                out_.emitCmpRaw(makeType(TypeKind::UInt), c.reg, REG_SCRATCH);
                out_.emitFlagToBool(resultCmp, c.reg);
            }
            lhs = c;
            lhs.type = makeType(TypeKind::Int);
            return;
        }
        if (isWideInteger(t)) {
            if (lhs.regHi < 0 || rhs.regHi < 0) error(cur(), "internal error: 64-bit comparison is missing high word");
            CType unsignedWord = makeType(TypeKind::UInt);
            if (cmp == CMP_EQ || cmp == CMP_NE) {
                out_.emitCmpRaw(unsignedWord, lhs.regHi, rhs.regHi);
                out_.emitFlagToBool(CMP_EQ, lhs.regHi);
                out_.emitCmpRaw(unsignedWord, lhs.reg, rhs.reg);
                out_.emitFlagToBool(CMP_EQ, lhs.reg);
                out_.emitBin(OP_AND, lhs.reg, lhs.regHi, lhs.reg);
                if (cmp == CMP_NE) {
                    out_.emitMovI(REG_SCRATCH, 1u);
                    out_.emitBin(OP_XOR, lhs.reg, REG_SCRATCH, lhs.reg);
                }
                freeTemp(lhs.regHi);
                lhs.regHi = -1;
                lhs.type = makeType(TypeKind::Int);
                freeExpr(rhs);
                return;
            }

            CmpOp highCmp = (cmp == CMP_LT || cmp == CMP_LE) ? CMP_LT : CMP_GT;
            CmpOp lowCmp = cmp;
            CType highType = t.kind == TypeKind::UInt ? makeType(TypeKind::UInt) : makeType(TypeKind::Int);
            int highEq = allocTemp();
            out_.emitCmpRaw(highType, lhs.regHi, rhs.regHi);
            out_.emitFlagToBool(highCmp, lhs.regHi);
            out_.emitFlagToBool(CMP_EQ, highEq);
            out_.emitCmpRaw(unsignedWord, lhs.reg, rhs.reg);
            out_.emitFlagToBool(lowCmp, lhs.reg);
            out_.emitBin(OP_AND, lhs.reg, highEq, lhs.reg);
            out_.emitBin(OP_OR, lhs.reg, lhs.regHi, lhs.reg);
            freeTemp(highEq);
            freeTemp(lhs.regHi);
            lhs.regHi = -1;
            lhs.type = makeType(TypeKind::Int);
            freeExpr(rhs);
            return;
        }
        out_.emitCmpRaw(t, lhs.reg, rhs.reg);
        out_.emitFlagToBool(cmp, lhs.reg);
        lhs.type = makeType(TypeKind::Int);
        freeExpr(rhs);
    }

    Expr emitIncDecLValue(Expr target, bool increment, bool prefix) {
        if (!target.isLValue || target.lvalue.isArray) {
            error(cur(), std::string(increment ? "++" : "--") + " requires a scalar lvalue");
        }
        LValue lv = target.lvalue;
        if (lv.type.isConst) error(cur(), "cannot modify a const-qualified object");
        Expr oldValue = emitLoadFromLValue(lv);
        if (prefix) {
            emitIncDecInPlace(oldValue, increment);
            emitStoreLValue(lv, oldValue);
            freeLValue(lv);
            return oldValue;
        }
        int newReg = allocTemp();
        int newHi = -1;
        out_.emitMov(oldValue.reg, newReg);
        if (isWideScalar(oldValue.type)) {
            if (oldValue.regHi < 0) error(cur(), "internal error: 64-bit postfix value is missing high word");
            newHi = allocTemp();
            out_.emitMov(oldValue.regHi, newHi);
        }
        Expr newValue = isWideScalar(oldValue.type) ? Expr{newReg, newHi, oldValue.type} : Expr{newReg, oldValue.type};
        emitIncDecInPlace(newValue, increment);
        emitStoreLValue(lv, newValue);
        freeLValue(lv);
        freeExpr(newValue);
        return oldValue;
    }

    void emitIncDecInPlace(Expr& e, bool increment) {
        e = ensureRValue(e);
        if (e.type.kind == TypeKind::Double) {
            Expr rhs = makeConstExpr64(doubleBits(1.0), e.type);
            Expr result = emitBinaryArithmetic(e, rhs, increment ? OP_ADD : OP_SUB, OP_ADDF, OP_ADD, true);
            e = result;
        } else if (e.type.kind == TypeKind::Float) {
            int one = allocTemp();
            out_.emitMovI(one, floatBits(1.0f));
            out_.emitBin(increment ? OP_ADDF : OP_SUBF, e.reg, one, e.reg);
            freeTemp(one);
        } else if (isInteger(e.type)) {
            if (isWideInteger(e.type)) {
                if (e.regHi < 0) error(cur(), "internal error: 64-bit increment/decrement is missing high word");
                Expr rhs = makeConstExpr64(1ull, e.type);
                rhs = materializeConst(rhs);
                Expr result = emitBinaryArithmetic(e, rhs, increment ? OP_ADD : OP_SUB, OP_ADDF, OP_ADD, true);
                e = result;
            } else if (increment) out_.emitInc(e.reg);
            else out_.emitDec(e.reg);
        } else if (isPointer(e.type)) {
            if (!e.type.pointee || isVoidType(*e.type.pointee)) error(cur(), "cannot increment/decrement void pointer");
            int step = allocTemp();
            out_.emitMovI(step, typeSizeBytes(*e.type.pointee));
            out_.emitBin(increment ? OP_ADD : OP_SUB, e.reg, step, e.reg);
            freeTemp(step);
        } else {
            error(cur(), "cannot increment/decrement non-numeric value");
        }
    }

    // ----- high-level expression IR -----
    struct HirReject {};

    struct HirLowerContext {
        std::unordered_map<std::string, uint32_t> useCount;
        std::unordered_map<std::string, int> keeperReg;
        std::vector<int> keepers;
    };

    HirExprPtr hirConst(uint32_t value, const CType& type) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Const;
        n->type = type;
        n->constValue = value;
        return n;
    }

    HirExprPtr hirVar(const std::string& name, const CType& type) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Var;
        n->type = type;
        n->name = name;
        return n;
    }

    HirExprPtr hirUnary(HirUnaryOp op, HirExprPtr value, const CType& type) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Unary;
        n->type = type;
        n->unaryOp = op;
        n->lhs = std::move(value);
        return n;
    }

    HirExprPtr hirBinary(HirBinaryOp op, HirExprPtr lhs, HirExprPtr rhs, const CType& type) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Binary;
        n->type = type;
        n->binaryOp = op;
        n->lhs = std::move(lhs);
        n->rhs = std::move(rhs);
        return n;
    }

    HirExprPtr hirCompare(CmpOp cmp, HirExprPtr lhs, HirExprPtr rhs) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Compare;
        n->type = makeType(TypeKind::Int);
        n->cmpOp = cmp;
        n->lhs = std::move(lhs);
        n->rhs = std::move(rhs);
        return n;
    }

    HirExprPtr hirCast(HirExprPtr value, const CType& type) const {
        auto n = std::make_shared<HirExpr>();
        n->kind = HirExprKind::Cast;
        n->type = type;
        n->lhs = std::move(value);
        return n;
    }

    CType hirScalarVarType(const std::string& name) {
        if (InlineArg* arg = findInlineArg(name)) {
            if (!isNumeric(arg->value.type)) throw HirReject();
            if (isWideScalar(arg->value.type)) throw HirReject();
            return arg->value.type;
        }
        const VarInfo* v = nullptr;
        if (const VarInfo* local = findLocalVarInfoPtr(name)) v = local;
        else if (auto global = globals_.find(name); global != globals_.end()) v = &global->second;
        if (!v) throw HirReject();
        if (containsVolatileQualification(v->type)) throw HirReject();
        if (v->isArray || isAggregate(v->type) || isPointer(v->type)) throw HirReject();
        if (isWideScalar(v->type)) throw HirReject();
        return v->type;
    }

    HirExprPtr hirCastIfNeeded(HirExprPtr value, const CType& type) const {
        if (sameType(value->type, type)) return value;
        return hirCast(std::move(value), type);
    }

    HirExprPtr hirMakeUnary(HirUnaryOp op, HirExprPtr value) {
        if (!value) throw HirReject();
        if (isVoidType(value->type) || isAggregate(value->type) || isPointer(value->type)) throw HirReject();
        switch (op) {
            case HirUnaryOp::Neg:
                if (!isNumeric(value->type)) throw HirReject();
                {
                    CType t = promotedIntegerType(value->type);
                    return hirUnary(op, hirCastIfNeeded(std::move(value), t), t);
                }
            case HirUnaryOp::BitNot:
                if (!isInteger(value->type)) throw HirReject();
                {
                    CType t = promotedIntegerType(value->type);
                    return hirUnary(op, hirCastIfNeeded(std::move(value), t), t);
                }
            case HirUnaryOp::LogicalNot:
                if (!isNumeric(value->type)) throw HirReject();
                return hirUnary(op, std::move(value), makeType(TypeKind::Int));
            case HirUnaryOp::SinF:
            case HirUnaryOp::CosF:
                if (!isNumeric(value->type)) throw HirReject();
                return hirUnary(op, hirCastIfNeeded(std::move(value), makeType(TypeKind::Float)), makeType(TypeKind::Float));
        }
        throw HirReject();
    }

    HirExprPtr hirMakeBinary(HirBinaryOp op, HirExprPtr lhs, HirExprPtr rhs) {
        if (!lhs || !rhs) throw HirReject();
        if (isVoidType(lhs->type) || isVoidType(rhs->type) ||
            isAggregate(lhs->type) || isAggregate(rhs->type) ||
            isPointer(lhs->type) || isPointer(rhs->type)) {
            throw HirReject();
        }
        if (isDoubleType(lhs->type) || isDoubleType(rhs->type)) throw HirReject();

        switch (op) {
            case HirBinaryOp::LogicalAnd:
            case HirBinaryOp::LogicalOr:
                if (!isNumeric(lhs->type) || !isNumeric(rhs->type)) throw HirReject();
                return hirBinary(op, std::move(lhs), std::move(rhs), makeType(TypeKind::Int));
            case HirBinaryOp::BitAnd:
            case HirBinaryOp::BitOr:
            case HirBinaryOp::BitXor: {
                if (!isInteger(lhs->type) || !isInteger(rhs->type)) throw HirReject();
                CType t = commonArithmeticType(lhs->type, rhs->type);
                return hirBinary(op, hirCastIfNeeded(std::move(lhs), t), hirCastIfNeeded(std::move(rhs), t), t);
            }
            case HirBinaryOp::Shl:
            case HirBinaryOp::Shr:
                if (!isInteger(lhs->type) || !isInteger(rhs->type)) throw HirReject();
                {
                    CType t = promotedIntegerType(lhs->type);
                    return hirBinary(op, hirCastIfNeeded(std::move(lhs), t), hirCastIfNeeded(std::move(rhs), makeType(TypeKind::UInt)), t);
                }
            case HirBinaryOp::Mod: {
                CType t = commonArithmeticType(lhs->type, rhs->type);
                if (t.kind == TypeKind::Float) throw HirReject();
                return hirBinary(op, hirCastIfNeeded(std::move(lhs), t), hirCastIfNeeded(std::move(rhs), t), t);
            }
            case HirBinaryOp::Add:
            case HirBinaryOp::Sub:
            case HirBinaryOp::Mul:
            case HirBinaryOp::Div: {
                if (!isNumeric(lhs->type) || !isNumeric(rhs->type)) throw HirReject();
                CType t = commonArithmeticType(lhs->type, rhs->type);
                return hirBinary(op, hirCastIfNeeded(std::move(lhs), t), hirCastIfNeeded(std::move(rhs), t), t);
            }
        }
        throw HirReject();
    }

    HirExprPtr hirMakeCompare(CmpOp cmp, HirExprPtr lhs, HirExprPtr rhs) {
        if (!lhs || !rhs) throw HirReject();
        if (!isNumeric(lhs->type) || !isNumeric(rhs->type) ||
            isAggregate(lhs->type) || isAggregate(rhs->type) ||
            isPointer(lhs->type) || isPointer(rhs->type)) {
            throw HirReject();
        }
        if (isDoubleType(lhs->type) || isDoubleType(rhs->type)) throw HirReject();
        CType t = commonArithmeticType(lhs->type, rhs->type);
        return hirCompare(cmp, hirCastIfNeeded(std::move(lhs), t), hirCastIfNeeded(std::move(rhs), t));
    }

    HirExprPtr hirMakeCast(HirExprPtr value, const CType& type) {
        if (!value || isVoidType(type) || isVoidType(value->type) ||
            isAggregate(type) || isAggregate(value->type) ||
            isPointer(type) || isPointer(value->type) ||
            isWideScalar(type) || isWideScalar(value->type)) {
            throw HirReject();
        }
        return hirCastIfNeeded(std::move(value), type);
    }

    bool hirIsConst(const HirExprPtr& n) const {
        return n && n->kind == HirExprKind::Const;
    }

    bool hirConstTruthy(const HirExprPtr& n) const {
        if (!hirIsConst(n)) return false;
        if (n->type.kind == TypeKind::Float) return bitsToFloat(n->constValue) != 0.0f;
        return n->constValue != 0u;
    }

    bool hirConstIsZero(const HirExprPtr& n) const {
        if (!hirIsConst(n)) return false;
        if (n->type.kind == TypeKind::Float) return bitsToFloat(n->constValue) == 0.0f;
        return n->constValue == 0u;
    }

    bool hirConstIsOne(const HirExprPtr& n) const {
        if (!hirIsConst(n)) return false;
        if (n->type.kind == TypeKind::Float) return bitsToFloat(n->constValue) == 1.0f;
        return n->constValue == 1u;
    }

    bool hirConstIsPowerOfTwo(const HirExprPtr& n) const {
        return hirIsConst(n) && n->type.kind != TypeKind::Float &&
               n->constValue != 0u && (n->constValue & (n->constValue - 1u)) == 0u;
    }

    uint32_t hirFoldCastConst(uint32_t value, const CType& from, const CType& to) {
        Expr e = makeConstExpr(value, from);
        e = convertExpr(e, to);
        if (!isPlainConst(e)) throw CompileError("internal HIR cast fold did not produce a constant");
        return e.constValue;
    }

    HirExprPtr hirFoldUnaryConst(HirUnaryOp op, const HirExprPtr& value, const CType& type) {
        if (!hirIsConst(value)) return nullptr;
        switch (op) {
            case HirUnaryOp::Neg:
                if (type.kind == TypeKind::Float) return hirConst(floatBits(-bitsToFloat(value->constValue)), type);
                if (isInteger(type)) return hirConst(truncateConstToType(0u - value->constValue, type), type);
                return nullptr;
            case HirUnaryOp::BitNot:
                if (isInteger(type)) return hirConst(truncateConstToType(~value->constValue, type), type);
                return nullptr;
            case HirUnaryOp::LogicalNot:
                return hirConst(hirConstTruthy(value) ? 0u : 1u, makeType(TypeKind::Int));
            case HirUnaryOp::SinF:
            case HirUnaryOp::CosF:
                return nullptr;
        }
        return nullptr;
    }

    HirExprPtr hirFoldBinaryConst(HirBinaryOp op, const HirExprPtr& lhs, const HirExprPtr& rhs, const CType& type) {
        if (!hirIsConst(lhs) || !hirIsConst(rhs)) return nullptr;
        uint32_t a = lhs->constValue;
        uint32_t b = rhs->constValue;
        switch (op) {
            case HirBinaryOp::LogicalAnd:
                return hirConst((hirConstTruthy(lhs) && hirConstTruthy(rhs)) ? 1u : 0u, makeType(TypeKind::Int));
            case HirBinaryOp::LogicalOr:
                return hirConst((hirConstTruthy(lhs) || hirConstTruthy(rhs)) ? 1u : 0u, makeType(TypeKind::Int));
            case HirBinaryOp::Add:
                if (type.kind == TypeKind::Float) return hirConst(floatBits(bitsToFloat(a) + bitsToFloat(b)), type);
                return hirConst(truncateConstToType(a + b, type), type);
            case HirBinaryOp::Sub:
                if (type.kind == TypeKind::Float) return hirConst(floatBits(bitsToFloat(a) - bitsToFloat(b)), type);
                return hirConst(truncateConstToType(a - b, type), type);
            case HirBinaryOp::Mul:
                if (type.kind == TypeKind::Float) return hirConst(floatBits(bitsToFloat(a) * bitsToFloat(b)), type);
                return hirConst(truncateConstToType(a * b, type), type);
            case HirBinaryOp::Div:
                if (type.kind == TypeKind::Float) return hirConst(floatBits(bitsToFloat(a) / bitsToFloat(b)), type);
                if (type.kind == TypeKind::UInt) return hirConst(b == 0u ? 0u : a / b, type);
                return hirConst(truncDivS32Const(a, b), type);
            case HirBinaryOp::Mod:
                if (type.kind == TypeKind::UInt) return hirConst(b == 0u ? 0u : a % b, type);
                return hirConst(truncModS32Const(a, b), type);
            case HirBinaryOp::BitAnd:
                return hirConst(truncateConstToType(a & b, type), type);
            case HirBinaryOp::BitOr:
                return hirConst(truncateConstToType(a | b, type), type);
            case HirBinaryOp::BitXor:
                return hirConst(truncateConstToType(a ^ b, type), type);
            case HirBinaryOp::Shl:
                return hirConst(truncateConstToType(a << (b & 31u), type), type);
            case HirBinaryOp::Shr:
                if (lhs->type.kind == TypeKind::UInt) return hirConst(a >> (b & 31u), type);
                return hirConst(static_cast<uint32_t>(static_cast<int32_t>(a) >> (b & 31u)), type);
        }
        return nullptr;
    }

    HirExprPtr hirFoldCompareConst(CmpOp cmp, const HirExprPtr& lhs, const HirExprPtr& rhs) {
        if (!hirIsConst(lhs) || !hirIsConst(rhs)) return nullptr;
        Expr a = makeConstExpr(lhs->constValue, lhs->type);
        Expr b = makeConstExpr(rhs->constValue, rhs->type);
        emitCompareToBool(cmp, a, b);
        if (!isPlainConst(a)) throw CompileError("internal HIR compare fold did not produce a constant");
        return hirConst(a.constValue, makeType(TypeKind::Int));
    }

    HirExprPtr optimizeHirExpression(HirExprPtr n) {
        if (!n) throw HirReject();
        switch (n->kind) {
            case HirExprKind::Const:
            case HirExprKind::Var:
                return n;
            case HirExprKind::Cast: {
                n->lhs = optimizeHirExpression(n->lhs);
                if (sameType(n->lhs->type, n->type)) return n->lhs;
                if (hirIsConst(n->lhs)) return hirConst(hirFoldCastConst(n->lhs->constValue, n->lhs->type, n->type), n->type);
                return n;
            }
            case HirExprKind::Unary: {
                n->lhs = optimizeHirExpression(n->lhs);
                if (HirExprPtr folded = hirFoldUnaryConst(n->unaryOp, n->lhs, n->type)) return folded;
                return n;
            }
            case HirExprKind::Compare: {
                n->lhs = optimizeHirExpression(n->lhs);
                n->rhs = optimizeHirExpression(n->rhs);
                if (HirExprPtr folded = hirFoldCompareConst(n->cmpOp, n->lhs, n->rhs)) return folded;
                return n;
            }
            case HirExprKind::Binary: {
                n->lhs = optimizeHirExpression(n->lhs);
                n->rhs = optimizeHirExpression(n->rhs);
                if (HirExprPtr folded = hirFoldBinaryConst(n->binaryOp, n->lhs, n->rhs, n->type)) return folded;

                switch (n->binaryOp) {
                    case HirBinaryOp::Add:
                        if (hirConstIsZero(n->rhs)) return n->lhs;
                        if (hirConstIsZero(n->lhs)) return n->rhs;
                        break;
                    case HirBinaryOp::Sub:
                        if (hirConstIsZero(n->rhs)) return n->lhs;
                        break;
                    case HirBinaryOp::Mul:
                        if (hirConstIsOne(n->rhs)) return n->lhs;
                        if (hirConstIsOne(n->lhs)) return n->rhs;
                        if (isInteger(n->type) && (hirConstIsZero(n->rhs) || hirConstIsZero(n->lhs))) {
                            return hirConst(0u, n->type);
                        }
                        if (isInteger(n->type) && hirConstIsPowerOfTwo(n->rhs)) {
                            return hirBinary(HirBinaryOp::Shl, n->lhs, hirConst(log2PowerOfTwo(n->rhs->constValue), makeType(TypeKind::UInt)), n->type);
                        }
                        if (isInteger(n->type) && hirConstIsPowerOfTwo(n->lhs)) {
                            return hirBinary(HirBinaryOp::Shl, n->rhs, hirConst(log2PowerOfTwo(n->lhs->constValue), makeType(TypeKind::UInt)), n->type);
                        }
                        break;
                    case HirBinaryOp::Div:
                        if (hirConstIsOne(n->rhs)) return n->lhs;
                        if (n->type.kind == TypeKind::UInt && hirConstIsPowerOfTwo(n->rhs)) {
                            return hirBinary(HirBinaryOp::Shr, n->lhs, hirConst(log2PowerOfTwo(n->rhs->constValue), makeType(TypeKind::UInt)), n->type);
                        }
                        break;
                    case HirBinaryOp::Mod:
                        if (n->type.kind == TypeKind::UInt && hirConstIsPowerOfTwo(n->rhs)) {
                            return hirBinary(HirBinaryOp::BitAnd, n->lhs, hirConst(n->rhs->constValue - 1u, n->type), n->type);
                        }
                        break;
                    case HirBinaryOp::BitAnd:
                        if (hirConstIsZero(n->rhs) || hirConstIsZero(n->lhs)) return hirConst(0u, n->type);
                        break;
                    case HirBinaryOp::BitOr:
                    case HirBinaryOp::BitXor:
                        if (hirConstIsZero(n->rhs)) return n->lhs;
                        if (hirConstIsZero(n->lhs)) return n->rhs;
                        break;
                    case HirBinaryOp::Shl:
                    case HirBinaryOp::Shr:
                        if (hirConstIsZero(n->rhs)) return n->lhs;
                        break;
                    case HirBinaryOp::LogicalAnd:
                        if (hirConstIsZero(n->lhs) || hirConstIsZero(n->rhs)) return hirConst(0u, makeType(TypeKind::Int));
                        if (hirIsConst(n->lhs) && hirConstTruthy(n->lhs)) return hirMakeUnary(HirUnaryOp::LogicalNot, hirMakeUnary(HirUnaryOp::LogicalNot, n->rhs));
                        if (hirIsConst(n->rhs) && hirConstTruthy(n->rhs)) return hirMakeUnary(HirUnaryOp::LogicalNot, hirMakeUnary(HirUnaryOp::LogicalNot, n->lhs));
                        break;
                    case HirBinaryOp::LogicalOr:
                        if (hirIsConst(n->lhs) && hirConstTruthy(n->lhs)) return hirConst(1u, makeType(TypeKind::Int));
                        if (hirIsConst(n->rhs) && hirConstTruthy(n->rhs)) return hirConst(1u, makeType(TypeKind::Int));
                        if (hirConstIsZero(n->lhs)) return hirMakeUnary(HirUnaryOp::LogicalNot, hirMakeUnary(HirUnaryOp::LogicalNot, n->rhs));
                        if (hirConstIsZero(n->rhs)) return hirMakeUnary(HirUnaryOp::LogicalNot, hirMakeUnary(HirUnaryOp::LogicalNot, n->lhs));
                        break;
                }
                return n;
            }
        }
        throw HirReject();
    }

    std::string hirOpName(HirBinaryOp op) const {
        switch (op) {
            case HirBinaryOp::Add: return "add";
            case HirBinaryOp::Sub: return "sub";
            case HirBinaryOp::Mul: return "mul";
            case HirBinaryOp::Div: return "div";
            case HirBinaryOp::Mod: return "mod";
            case HirBinaryOp::BitAnd: return "and";
            case HirBinaryOp::BitOr: return "or";
            case HirBinaryOp::BitXor: return "xor";
            case HirBinaryOp::Shl: return "shl";
            case HirBinaryOp::Shr: return "shr";
            case HirBinaryOp::LogicalAnd: return "land";
            case HirBinaryOp::LogicalOr: return "lor";
        }
        return "?";
    }

    std::string hirOpName(HirUnaryOp op) const {
        switch (op) {
            case HirUnaryOp::Neg: return "neg";
            case HirUnaryOp::BitNot: return "not";
            case HirUnaryOp::LogicalNot: return "lnot";
            case HirUnaryOp::SinF: return "sinf";
            case HirUnaryOp::CosF: return "cosf";
        }
        return "?";
    }

    std::string hirKey(const HirExprPtr& n) const {
        if (!n) return "<null>";
        std::ostringstream ss;
        ss << typeName(n->type) << ":";
        switch (n->kind) {
            case HirExprKind::Const:
                ss << "c:" << n->constValue;
                break;
            case HirExprKind::Var:
                ss << "v:" << n->name;
                break;
            case HirExprKind::Unary:
                ss << "u:" << hirOpName(n->unaryOp) << "(" << hirKey(n->lhs) << ")";
                break;
            case HirExprKind::Binary:
                ss << "b:" << hirOpName(n->binaryOp) << "(" << hirKey(n->lhs) << "," << hirKey(n->rhs) << ")";
                break;
            case HirExprKind::Compare:
                ss << "cmp:" << static_cast<int>(n->cmpOp) << "(" << hirKey(n->lhs) << "," << hirKey(n->rhs) << ")";
                break;
            case HirExprKind::Cast:
                ss << "cast:" << typeName(n->type) << "(" << hirKey(n->lhs) << ")";
                break;
        }
        return ss.str();
    }

    uint32_t hirCost(const HirExprPtr& n) const {
        if (!n) return 0;
        switch (n->kind) {
            case HirExprKind::Const: return 0;
            case HirExprKind::Var: return 3;
            case HirExprKind::Cast: return 1 + hirCost(n->lhs);
            case HirExprKind::Unary:
                return (n->unaryOp == HirUnaryOp::SinF || n->unaryOp == HirUnaryOp::CosF ? 6u : 1u) + hirCost(n->lhs);
            case HirExprKind::Compare: return 2 + hirCost(n->lhs) + hirCost(n->rhs);
            case HirExprKind::Binary: return 1 + hirCost(n->lhs) + hirCost(n->rhs);
        }
        return 0;
    }

    void countHirUses(const HirExprPtr& n, HirLowerContext& ctx) const {
        if (!n) return;
        ctx.useCount[hirKey(n)]++;
        countHirUses(n->lhs, ctx);
        countHirUses(n->rhs, ctx);
    }

    bool shouldCacheHirNode(const HirExprPtr& n, const HirLowerContext& ctx) const {
        if (!n || n->kind == HirExprKind::Const || n->kind == HirExprKind::Var) return false;
        auto it = ctx.useCount.find(hirKey(n));
        return it != ctx.useCount.end() && it->second > 1 && hirCost(n) >= 4;
    }

    Expr lowerHirExpression(const HirExprPtr& n) {
        HirLowerContext ctx;
        countHirUses(n, ctx);
        Expr result = lowerHirNode(n, ctx);
        for (int r : ctx.keepers) freeTemp(r);
        return result;
    }

    Expr lowerHirNode(const HirExprPtr& n, HirLowerContext& ctx) {
        std::string key = hirKey(n);
        auto cached = ctx.keeperReg.find(key);
        if (cached != ctx.keeperReg.end()) {
            int r = allocTemp();
            out_.emitMov(cached->second, r);
            return Expr{r, n->type};
        }

        Expr value = lowerHirNodeUncached(n, ctx);
        if (shouldCacheHirNode(n, ctx) && freeTempCount() >= 12) {
            value = ensureRValue(value);
            int keeper = allocTemp();
            out_.emitMov(value.reg, keeper);
            ctx.keeperReg[key] = keeper;
            ctx.keepers.push_back(keeper);
        }
        return value;
    }

    Expr lowerHirNodeUncached(const HirExprPtr& n, HirLowerContext& ctx) {
        switch (n->kind) {
            case HirExprKind::Const:
                return makeConstExpr(n->constValue, n->type);
            case HirExprKind::Var:
                return ensureRValue(makeVarExpr(n->name));
            case HirExprKind::Cast:
                return convertExpr(lowerHirNode(n->lhs, ctx), n->type);
            case HirExprKind::Unary: {
                Expr value = lowerHirNode(n->lhs, ctx);
                if (n->unaryOp == HirUnaryOp::Neg) {
                    if (isPlainConst(value)) {
                        if (value.type.kind == TypeKind::Float) return makeConstExpr(floatBits(-bitsToFloat(value.constValue)), value.type);
                        return makeConstExpr(truncateConstToType(0u - value.constValue, value.type), value.type);
                    }
                    value = ensureRValue(value);
                    int z = allocTemp();
                    if (value.type.kind == TypeKind::Float) {
                        out_.emitMovI(z, floatBits(0.0f));
                        out_.emitBin(OP_SUBF, z, value.reg, value.reg);
                    } else {
                        out_.emitMovI(z, 0u);
                        out_.emitBin(OP_SUB, z, value.reg, value.reg);
                    }
                    freeTemp(z);
                    return value;
                }
                if (n->unaryOp == HirUnaryOp::BitNot) {
                    if (isPlainConst(value)) return makeConstExpr(truncateConstToType(~value.constValue, value.type), value.type);
                    value = ensureRValue(value);
                    out_.emitUnary(OP_NOT, value.reg, value.reg);
                    return value;
                }
                if (n->unaryOp == HirUnaryOp::LogicalNot) {
                    value = emitTruthy(value);
                    if (isPlainConst(value)) return makeConstExpr(value.constValue ? 0u : 1u, makeType(TypeKind::Int));
                    value = ensureRValue(value);
                    out_.emitMovI(REG_SCRATCH, 1u);
                    out_.emitBin(OP_XOR, value.reg, REG_SCRATCH, value.reg);
                    value.type = makeType(TypeKind::Int);
                    return value;
                }
                if (n->unaryOp == HirUnaryOp::SinF || n->unaryOp == HirUnaryOp::CosF) {
                    value = convertExpr(value, makeType(TypeKind::Float));
                    value = ensureRValue(value);
                    out_.emitUnary(n->unaryOp == HirUnaryOp::SinF ? OP_SINF : OP_COSF, value.reg, value.reg);
                    value.type = makeType(TypeKind::Float);
                    return value;
                }
                throw CompileError("internal error: invalid HIR unary op");
            }
            case HirExprKind::Compare: {
                Expr lhs = lowerHirNode(n->lhs, ctx);
                Expr rhs = parseNestedPreserving(lhs, [&]() { return lowerHirNode(n->rhs, ctx); });
                emitCompareToBool(n->cmpOp, lhs, rhs);
                return lhs;
            }
            case HirExprKind::Binary: {
                Expr lhs = lowerHirNode(n->lhs, ctx);
                if (n->binaryOp == HirBinaryOp::LogicalAnd || n->binaryOp == HirBinaryOp::LogicalOr) {
                    // RHS keepers cannot escape a branch that may never execute.
                    return emitShortCircuit(lhs, n->binaryOp == HirBinaryOp::LogicalOr,
                        [&]() { return lowerHirExpression(n->rhs); });
                }
                Expr rhs = parseNestedPreserving(lhs, [&]() { return lowerHirNode(n->rhs, ctx); });
                switch (n->binaryOp) {
                    case HirBinaryOp::Add:
                        return emitBinaryArithmetic(lhs, rhs, OP_ADD, OP_ADDF, OP_ADD, true);
                    case HirBinaryOp::Sub:
                        return emitBinaryArithmetic(lhs, rhs, OP_SUB, OP_SUBF, OP_SUB, true);
                    case HirBinaryOp::Mul:
                        return emitBinaryArithmetic(lhs, rhs, OP_MUL, OP_MULF, OP_MUL, true);
                    case HirBinaryOp::Div:
                        return emitDiv(lhs, rhs);
                    case HirBinaryOp::Mod:
                        return emitMod(lhs, rhs);
                    case HirBinaryOp::BitAnd:
                        return emitBitwise(lhs, rhs, "&");
                    case HirBinaryOp::BitOr:
                        return emitBitwise(lhs, rhs, "|");
                    case HirBinaryOp::BitXor:
                        return emitBitwise(lhs, rhs, "^");
                    case HirBinaryOp::Shl:
                        return emitShift(lhs, rhs, true);
                    case HirBinaryOp::Shr:
                        return emitShift(lhs, rhs, false);
                    case HirBinaryOp::LogicalAnd:
                    case HirBinaryOp::LogicalOr:
                        throw CompileError("internal error: logical HIR bypassed short-circuit lowering");
                }
                throw CompileError("internal error: invalid HIR binary op");
            }
        }
        throw CompileError("internal error: invalid HIR node kind");
    }

    bool tryParseHighLevelExpression(Expr& out) {
        if (optimizationLevel_ < 3 || hirParseDepth_ != 0) return false;
        size_t savedPos = pos_;
        hirParseDepth_++;
        try {
            HirExprPtr hir = parseHirExpression();
            if (pos_ == savedPos || isAssignmentOp(cur().text) || cur().text == "?" || cur().text == ",") throw HirReject();
            hir = optimizeHirExpression(hir);
            out = lowerHirExpression(hir);
            hirParseDepth_--;
            return true;
        } catch (const HirReject&) {
            hirParseDepth_--;
            pos_ = savedPos;
            return false;
        }
    }

    HirExprPtr parseHirExpression() { return parseHirLogicalOr(); }

    HirExprPtr parseHirLogicalOr() {
        HirExprPtr lhs = parseHirLogicalAnd();
        while (match("||")) {
            lhs = hirMakeBinary(HirBinaryOp::LogicalOr, lhs, parseHirLogicalAnd());
        }
        return lhs;
    }

    HirExprPtr parseHirLogicalAnd() {
        HirExprPtr lhs = parseHirBitwiseOr();
        while (match("&&")) {
            lhs = hirMakeBinary(HirBinaryOp::LogicalAnd, lhs, parseHirBitwiseOr());
        }
        return lhs;
    }

    HirExprPtr parseHirBitwiseOr() {
        HirExprPtr lhs = parseHirBitwiseXor();
        while (match("|")) lhs = hirMakeBinary(HirBinaryOp::BitOr, lhs, parseHirBitwiseXor());
        return lhs;
    }

    HirExprPtr parseHirBitwiseXor() {
        HirExprPtr lhs = parseHirBitwiseAnd();
        while (match("^")) lhs = hirMakeBinary(HirBinaryOp::BitXor, lhs, parseHirBitwiseAnd());
        return lhs;
    }

    HirExprPtr parseHirBitwiseAnd() {
        HirExprPtr lhs = parseHirEquality();
        while (match("&")) lhs = hirMakeBinary(HirBinaryOp::BitAnd, lhs, parseHirEquality());
        return lhs;
    }

    HirExprPtr parseHirEquality() {
        HirExprPtr lhs = parseHirRelational();
        for (;;) {
            if (match("==")) lhs = hirMakeCompare(CMP_EQ, lhs, parseHirRelational());
            else if (match("!=")) lhs = hirMakeCompare(CMP_NE, lhs, parseHirRelational());
            else break;
        }
        return lhs;
    }

    HirExprPtr parseHirRelational() {
        HirExprPtr lhs = parseHirShift();
        for (;;) {
            if (match("<")) lhs = hirMakeCompare(CMP_LT, lhs, parseHirShift());
            else if (match(">")) lhs = hirMakeCompare(CMP_GT, lhs, parseHirShift());
            else if (match("<=")) lhs = hirMakeCompare(CMP_LE, lhs, parseHirShift());
            else if (match(">=")) lhs = hirMakeCompare(CMP_GE, lhs, parseHirShift());
            else break;
        }
        return lhs;
    }

    HirExprPtr parseHirShift() {
        HirExprPtr lhs = parseHirAdditive();
        for (;;) {
            if (match("<<")) lhs = hirMakeBinary(HirBinaryOp::Shl, lhs, parseHirAdditive());
            else if (match(">>")) lhs = hirMakeBinary(HirBinaryOp::Shr, lhs, parseHirAdditive());
            else break;
        }
        return lhs;
    }

    HirExprPtr parseHirAdditive() {
        HirExprPtr lhs = parseHirMultiplicative();
        for (;;) {
            if (match("+")) lhs = hirMakeBinary(HirBinaryOp::Add, lhs, parseHirMultiplicative());
            else if (match("-")) lhs = hirMakeBinary(HirBinaryOp::Sub, lhs, parseHirMultiplicative());
            else break;
        }
        return lhs;
    }

    HirExprPtr parseHirMultiplicative() {
        HirExprPtr lhs = parseHirUnary();
        for (;;) {
            if (match("*")) lhs = hirMakeBinary(HirBinaryOp::Mul, lhs, parseHirUnary());
            else if (match("/")) lhs = hirMakeBinary(HirBinaryOp::Div, lhs, parseHirUnary());
            else if (match("%")) lhs = hirMakeBinary(HirBinaryOp::Mod, lhs, parseHirUnary());
            else break;
        }
        return lhs;
    }

    HirExprPtr parseHirUnary() {
        if (match("+")) {
            HirExprPtr value = parseHirUnary();
            if (!isNumeric(value->type)) throw HirReject();
            CType t = promotedIntegerType(value->type);
            return hirCastIfNeeded(std::move(value), t);
        }
        if (match("-")) return hirMakeUnary(HirUnaryOp::Neg, parseHirUnary());
        if (match("~")) return hirMakeUnary(HirUnaryOp::BitNot, parseHirUnary());
        if (match("!")) return hirMakeUnary(HirUnaryOp::LogicalNot, parseHirUnary());
        if (cur().text == "++" || cur().text == "--" || cur().text == "&" || cur().text == "*") throw HirReject();
        if (cur().text == "(" && isTypeToken(cur(1)) && isCastAhead()) {
            expect("(");
            CType to = parseType();
            expect(")");
            return hirMakeCast(parseHirUnary(), to);
        }
        return parseHirPostfix();
    }

    HirExprPtr parseHirPostfix() {
        HirExprPtr e = parseHirPrimary();
        if (cur().text == "[" || cur().text == "." || cur().text == "->" ||
            cur().text == "++" || cur().text == "--") {
            throw HirReject();
        }
        return e;
    }

    HirExprPtr parseHirPrimary() {
        if (cur().text == "true" || cur().text == "false") {
            bool value = cur().text == "true";
            pos_++;
            return hirConst(value ? 1u : 0u, makeBoolType());
        }

        if (cur().kind == TokKind::Number) {
            Token t = cur();
            if (t.numKind == NumKind::Double) throw HirReject();
            if (t.literalBits == 64) throw HirReject();
            pos_++;
            CType type = makeType(TypeKind::Int);
            if (t.numKind == NumKind::Float) type = makeType(TypeKind::Float);
            else if (t.numKind == NumKind::UInt) type = makeType(TypeKind::UInt);
            return hirConst(t.uvalue, type);
        }

        if (match("(")) {
            HirExprPtr r = parseHirExpression();
            if (!match(")")) throw HirReject();
            return r;
        }

        if (cur().kind == TokKind::Ident) {
            std::string name = expectIdent();
            if (match("(")) {
                if (name != "sin" && name != "sinf" && name != "cos" && name != "cosf") throw HirReject();
                HirExprPtr angle = parseHirExpression();
                if (!match(")")) throw HirReject();
                return hirMakeUnary((name == "sin" || name == "sinf") ? HirUnaryOp::SinF : HirUnaryOp::CosF, angle);
            }
            auto enumIt = enumConstants_.find(name);
            if (enumIt != enumConstants_.end()) return hirConst(enumIt->second.constValue, enumIt->second.type);
            return hirVar(name, hirScalarVarType(name));
        }

        throw HirReject();
    }

    // ----- top-level/functions -----
    bool tokenRangeHasInlineUnsafeOperator(size_t begin, size_t end, const std::set<std::string>& paramNames) const {
        static const std::set<std::string> unsafe = {
            "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", "++", "--"
        };
        for (size_t i = begin; i < end; ++i) {
            if (unsafe.count(toks_[i].text)) return true;
            if (toks_[i].kind == TokKind::Ident && i + 1 < end && toks_[i + 1].text == "(") return true;
            if (toks_[i].kind == TokKind::Ident && !paramNames.count(toks_[i].text)) return true;
            if (toks_[i].kind == TokKind::String) return true;
        }
        return false;
    }

    bool detectInlineReturnBody(size_t bodyStart, const std::vector<ParamInfo>& params, size_t& exprStart, size_t& exprEnd) const {
        if (bodyStart >= toks_.size() || toks_[bodyStart].text != "{") return false;
        size_t p = bodyStart + 1;
        if (p >= toks_.size() || toks_[p].text != "return") return false;
        exprStart = p + 1;

        int parenDepth = 0;
        int bracketDepth = 0;
        for (p = exprStart; p < toks_.size(); ++p) {
            const std::string& text = toks_[p].text;
            if (text == "(") parenDepth++;
            else if (text == ")") parenDepth--;
            else if (text == "[") bracketDepth++;
            else if (text == "]") bracketDepth--;
            else if (text == ";" && parenDepth == 0 && bracketDepth == 0) {
                exprEnd = p;
                break;
            }
            if (parenDepth < 0 || bracketDepth < 0) return false;
        }
        if (p >= toks_.size() || exprStart == exprEnd) return false;
        if (exprEnd + 1 >= toks_.size() || toks_[exprEnd + 1].text != "}") return false;
        std::set<std::string> paramNames;
        for (const ParamInfo& param : params) paramNames.insert(param.name);
        if (tokenRangeHasInlineUnsafeOperator(exprStart, exprEnd, paramNames)) return false;
        return exprEnd - exprStart <= 96;
    }

    void parseFunctionOrPrototype() {
        if (functionHeaderHasBodyAhead()) parseFunction();
        else parseFunctionPrototype();
    }

    void parseFunctionPrototype() {
        if (!match("extern")) match("static");
        CType retType = parsePointerDeclaratorPrefix(parseType(false));
        Token nameToken = cur();
        std::string name = expectIdent();
        bool variadic = false;
        std::vector<ParamInfo> params = parseFunctionParamList(false, &variadic);
        registerFunctionSignature(nameToken, name, retType, params, false, variadic);
        expect(";");
    }

    void parseFunction() {
        if (!match("extern")) match("static");
        CType retType = parsePointerDeclaratorPrefix(parseType(false));
        Token nameToken = cur();
        std::string name = expectIdent();
        bool variadic = false;
        std::vector<ParamInfo> params = parseFunctionParamList(true, &variadic);

        std::string label = functionLabel(name);
        registerFunctionSignature(nameToken, name, retType, params, true, variadic);
        auto& info = functions_[name];
        info.inlineCandidate = false;
        info.inlineExprStart = 0;
        info.inlineExprEnd = 0;
        size_t inlineExprStart = 0;
        size_t inlineExprEnd = 0;
        if (optimizationLevel_ >= 2 && !isVoidType(retType) && !isAggregate(retType) && detectInlineReturnBody(pos_, params, inlineExprStart, inlineExprEnd)) {
            info.inlineCandidate = true;
            info.inlineExprStart = inlineExprStart;
            info.inlineExprEnd = inlineExprEnd;
        }

        currentFunction_ = name;
        currentReturnType_ = retType;
        currentHasHiddenReturn_ = isAggregate(retType);
        currentHiddenReturnOffset_ = 0;
        localScopes_.clear();
        freeFrameRanges_.clear();
        std::memset(tempUsed_, 0, sizeof(tempUsed_));
        nextFrameOffset_ = 1;
        currentFrameSize_ = 0;
        out_.markLabel(label);
        emitFunctionPrologue();
        pushLocalScope();

        uint32_t hiddenReturnWords = currentHasHiddenReturn_ ? 1u : 0u;
        uint32_t totalParamWords = hiddenReturnWords;
        for (const ParamInfo& param : params) totalParamWords += typeSize(param.type);
        if (currentHasHiddenReturn_) {
            int64_t hiddenOffset = -1 - static_cast<int64_t>(totalParamWords);
            if (hiddenOffset < std::numeric_limits<int32_t>::min()) error(cur(), "too many function parameters");
            currentHiddenReturnOffset_ = static_cast<int32_t>(hiddenOffset);
        }
        uint32_t paramWordOffset = hiddenReturnWords;
        for (size_t i = 0; i < params.size(); ++i) {
            int64_t offset = -1 - static_cast<int64_t>(totalParamWords) + static_cast<int64_t>(paramWordOffset);
            if (offset < std::numeric_limits<int32_t>::min() || offset > std::numeric_limits<int32_t>::max()) {
                error(cur(), "too many function parameters");
            }
            addParamVar(params[i].name, params[i].type, static_cast<int32_t>(offset));
            paramWordOffset += typeSize(params[i].type);
        }

        parseBlock(false);
        if (!isVoidType(retType)) {
            if (isAggregate(retType)) {
                int dst = emitHiddenReturnAddress();
                emitZeroWordsAtAddress(dst, typeSize(retType));
                freeTemp(dst);
            } else {
                out_.emitMovI(REG_RET, 0u);
                if (isWideScalar(retType)) out_.emitMovI(REG_RET_HI, 0u);
            }
        }
        emitFunctionEpilogue();
        out_.emitRet();
        popLocalScope();
        info.frameSize = currentFrameSize_;
        patchFunctionFrameSize();
        localScopes_.clear();
        freeFrameRanges_.clear();
        currentFunction_.clear();
        currentReturnType_ = makeType(TypeKind::Void);
        currentHasHiddenReturn_ = false;
        currentHiddenReturnOffset_ = 0;
    }

    void parseBlock(bool createsScope = true) {
        expect("{");
        if (createsScope) pushLocalScope();
        while (!match("}")) {
            if (isEnd()) error(cur(), "unexpected end of file inside block");
            parseStatement();
        }
        if (createsScope) popLocalScope();
    }

    void parseScopedStatement() {
        if (cur().text == "{") {
            parseBlock();
            return;
        }
        pushLocalScope();
        parseStatement();
        popLocalScope();
    }

    // ----- statements -----
    void parseStatement() {
        if (match(";")) return;
        if (cur().text == "{") { parseBlock(); return; }

        if (cur().kind == TokKind::Ident && cur(1).text == ":") { parseUserLabel(); return; }
        if (cur().text == "case") { parseCaseLabel(); return; }
        if (cur().text == "default") { parseDefaultLabel(); return; }
        if (isDeclarationStart(cur())) { parseDeclaration(); return; }
        if (cur().text == "if") { parseIf(); return; }
        if (cur().text == "while") { parseWhile(); return; }
        if (cur().text == "do") { parseDoWhile(); return; }
        if (cur().text == "for") { parseFor(); return; }
        if (cur().text == "switch") { parseSwitch(); return; }
        if (cur().text == "goto") { parseGoto(); return; }
        if (cur().text == "return") { parseReturn(); return; }
        if (cur().text == "break") { parseBreak(); return; }
        if (cur().text == "continue") { parseContinue(); return; }

        if (isExecInstrStatementAhead()) {
            parseExecInstrStatement();
            expect(";");
            return;
        }

        if (cur().kind == TokKind::Ident && cur(1).text == "(" && isVoidBuiltin(cur().text)) {
            parseVoidBuiltinStatement();
            expect(";");
            return;
        }

        Expr r = parseExpression();
        expect(";");
        freeExpr(r);
    }

    bool isAssignmentAhead() const {
        if (cur().kind != TokKind::Ident) return false;
        if (cur(1).text == "=" || cur(1).text == "+=" || cur(1).text == "-=" || cur(1).text == "*=" || cur(1).text == "/=" || cur(1).text == "%=" || cur(1).text == "&=" || cur(1).text == "|=" || cur(1).text == "^=" || cur(1).text == "<<=" || cur(1).text == ">>=") return true;
        if (cur(1).text != "[") return false;
        int depth = 0;
        for (size_t p = pos_ + 1; p < toks_.size(); ++p) {
            const std::string& t = toks_[p].text;
            if (t == "[") depth++;
            else if (t == "]") {
                depth--;
                if (depth == 0) {
                    if (p + 1 >= toks_.size()) return false;
                    const std::string& n = toks_[p + 1].text;
                    return n == "=" || n == "+=" || n == "-=" || n == "*=" || n == "/=" || n == "%=" || n == "&=" || n == "|=" || n == "^=" || n == "<<=" || n == ">>=";
                }
            }
        }
        return false;
    }

    Expr literalExpr(const Token& t) {
        CType type = makeType(TypeKind::Int);
        if (t.numKind == NumKind::Double) type = makeType(TypeKind::Double);
        else if (t.numKind == NumKind::Float) type = makeType(TypeKind::Float);
        else if (t.numKind == NumKind::UInt) type = t.literalBits == 64 ? makeIntType(64, true) : makeType(TypeKind::UInt);
        else type = t.literalBits == 64 ? makeIntType(64, false) : makeType(TypeKind::Int);
        return isWideScalar(type) ? makeConstExpr64(t.u64value, type) : makeConstExpr(t.uvalue, type);
    }

    uint32_t checkedSizeofBytes(const CType& type, bool isArray = false, uint32_t length = 1) {
        if (isVoidType(type)) error(cur(), "sizeof cannot be applied to void");
        uint64_t bytes = typeSizeBytes(type);
        if (isArray) bytes *= length;
        if (bytes > std::numeric_limits<uint32_t>::max()) error(cur(), "sizeof result exceeds uint32_t");
        return static_cast<uint32_t>(bytes);
    }

    Expr parseSizeofValue() {
        if (cur().text == "(" && isTypeToken(cur(1))) {
            expect("(");
            CType type = parseType();
            std::vector<uint32_t> dimensions;
            while (match("[")) {
                dimensions.push_back(parseArrayLengthLiteral());
                expect("]");
            }
            for (size_t i = dimensions.size(); i-- > 0;) type = makeArray(type, dimensions[i]);
            expect(")");
            return makeConstExpr(checkedSizeofBytes(type), makeType(TypeKind::UInt));
        }
        if (cur().text == "(" && cur(1).kind == TokKind::String) {
            expect("(");
            uint64_t bytes = 1;
            while (cur().kind == TokKind::String) {
                bytes += cur().stringValue.size();
                pos_++;
            }
            expect(")");
            if (bytes > std::numeric_limits<uint32_t>::max()) error(cur(), "sizeof string result exceeds uint32_t");
            return makeConstExpr(static_cast<uint32_t>(bytes), makeType(TypeKind::UInt));
        }

        ByteEmitter savedOut = out_;
        bool savedTemps[32];
        std::memcpy(savedTemps, tempUsed_, sizeof(savedTemps));
        std::vector<CallSiteInfo> savedCallSites = callSites_;
        std::vector<LocalScope> savedScopes = localScopes_;
        std::vector<FrameRange> savedFreeRanges = freeFrameRanges_;
        uint32_t savedNextFrameOffset = nextFrameOffset_;
        uint32_t savedCurrentFrameSize = currentFrameSize_;
        int savedLabelCounter = labelCounter_;

        Expr operand;
        if (match("(")) {
            operand = parseExpression();
            expect(")");
        } else {
            operand = parseUnary();
        }
        uint32_t bytes = operand.isLValue && operand.lvalue.isArray
            ? checkedSizeofBytes(operand.lvalue.type, true, operand.lvalue.length)
            : checkedSizeofBytes(operand.type);

        out_ = std::move(savedOut);
        std::memcpy(tempUsed_, savedTemps, sizeof(savedTemps));
        callSites_ = std::move(savedCallSites);
        localScopes_ = std::move(savedScopes);
        freeFrameRanges_ = std::move(savedFreeRanges);
        nextFrameOffset_ = savedNextFrameOffset;
        currentFrameSize_ = savedCurrentFrameSize;
        labelCounter_ = savedLabelCounter;
        return makeConstExpr(bytes, makeType(TypeKind::UInt));
    }

    Expr parseConstPrimary() {
        if (cur().text == "true" || cur().text == "false") {
            bool value = cur().text == "true";
            pos_++;
            return makeConstExpr(value ? 1u : 0u, makeBoolType());
        }
        if (cur().kind == TokKind::Number) {
            Token t = cur();
            pos_++;
            return literalExpr(t);
        }
        if (match("(")) {
            Expr value = parseConstantExpression();
            expect(")");
            return value;
        }
        if (cur().kind == TokKind::Ident) {
            Token nameToken = cur();
            std::string name = expectIdent();
            auto eit = enumConstants_.find(name);
            if (eit != enumConstants_.end()) return eit->second;
            auto git = globals_.find(name);
            if (git != globals_.end() && git->second.hasStorage && git->second.isArray) {
                const VarInfo& var = git->second;
                uint64_t address = static_cast<uint64_t>(var.globalAddr) * 4u;
                if (address > std::numeric_limits<uint32_t>::max()) error(nameToken, "global byte address overflow");
                return makeConstExpr(static_cast<uint32_t>(address), makePointer(var.type));
            }
            error(nameToken, "identifier is not an integer constant or address constant: " + name);
        }
        error(cur(), "expected constant expression");
    }

    Expr parseConstUnary() {
        if (match("sizeof")) return parseSizeofValue();
        if (match("+")) {
            Expr value = parseConstUnary();
            if (!isNumeric(value.type)) error(cur(), "unary + requires numeric operand");
            return convertExpr(value, promotedIntegerType(value.type));
        }
        if (match("-")) {
            Expr value = parseConstUnary();
            if (!isNumeric(value.type)) error(cur(), "unary - requires numeric operand");
            value = convertExpr(value, promotedIntegerType(value.type));
            if (value.type.kind == TypeKind::Double) return makeConstExpr64(doubleBits(-bitsToDouble(constAsU64(value))), value.type);
            if (value.type.kind == TypeKind::Float) return makeConstExpr(floatBits(-bitsToFloat(value.constValue)), value.type);
            if (isWideInteger(value.type)) return makeConstExpr64(truncateConst64ToType(0ull - constAsU64(value), value.type), value.type);
            return makeConstExpr(truncateConstToType(0u - value.constValue, value.type), value.type);
        }
        if (match("~")) {
            Expr value = parseConstUnary();
            if (!isInteger(value.type)) error(cur(), "~ requires an integer operand");
            value = convertExpr(value, promotedIntegerType(value.type));
            if (isWideInteger(value.type)) return makeConstExpr64(truncateConst64ToType(~constAsU64(value), value.type), value.type);
            return makeConstExpr(truncateConstToType(~value.constValue, value.type), value.type);
        }
        if (match("!")) {
            Expr value = parseConstUnary();
            return makeConstExpr(constTruthyValue(value) ? 0u : 1u, makeType(TypeKind::Int));
        }
        if (match("&")) {
            Token nameToken = cur();
            std::string name = expectIdent();
            auto git = globals_.find(name);
            if (git == globals_.end() || !git->second.hasStorage) error(nameToken, "address constant requires a defined global object");
            const VarInfo& var = git->second;
            uint64_t address = static_cast<uint64_t>(var.globalAddr) * 4u;
            if (var.compactScalar || var.wordReserved) address += var.byteOffset;
            CType pointedType = var.type;
            if (match("[")) {
                Expr index = parseConstantExpression();
                if (!isInteger(index.type)) error(nameToken, "address constant index must be integer");
                int64_t signedIndex = isWideInteger(index.type) ? constAsI64(index) : static_cast<int32_t>(index.constValue);
                address += static_cast<uint64_t>(signedIndex * static_cast<int64_t>(typeSizeBytes(var.type)));
                expect("]");
            }
            if (address > std::numeric_limits<uint32_t>::max()) error(nameToken, "global byte address overflow");
            return makeConstExpr(static_cast<uint32_t>(address), makePointer(pointedType));
        }
        if (cur().text == "(" && isTypeToken(cur(1)) && isCastAhead()) {
            expect("(");
            CType target = parseType();
            if (isVoidType(target)) error(cur(), "void cast is not an integer constant expression");
            expect(")");
            return convertExpr(parseConstUnary(), target);
        }
        return parseConstPrimary();
    }

    Expr parseConstMultiplicative() {
        Expr lhs = parseConstUnary();
        for (;;) {
            if (match("*")) lhs = emitBinaryArithmetic(lhs, parseConstUnary(), OP_MUL, OP_MULF, OP_MUL, true);
            else if (match("/")) {
                Expr rhs = parseConstUnary();
                if (constIsZero(rhs)) error(cur(), "division by zero in constant expression");
                lhs = emitDiv(lhs, rhs);
            } else if (match("%")) {
                Expr rhs = parseConstUnary();
                if (constIsZero(rhs)) error(cur(), "division by zero in constant expression");
                lhs = emitMod(lhs, rhs);
            } else break;
        }
        return lhs;
    }

    Expr parseConstAdditive() {
        Expr lhs = parseConstMultiplicative();
        for (;;) {
            bool add = false;
            if (match("+")) add = true;
            else if (!match("-")) break;
            Expr rhs = parseConstMultiplicative();
            if (isPointer(lhs.type) || isPointer(rhs.type)) {
                if (isPointer(lhs.type) && isInteger(rhs.type)) {
                    int64_t offset = isWideInteger(rhs.type) ? constAsI64(rhs) : static_cast<int32_t>(rhs.constValue);
                    uint32_t scale = typeSizeBytes(*lhs.type.pointee);
                    lhs.constValue = add ? lhs.constValue + static_cast<uint32_t>(offset * scale)
                                         : lhs.constValue - static_cast<uint32_t>(offset * scale);
                } else if (add && isInteger(lhs.type) && isPointer(rhs.type)) {
                    int64_t offset = isWideInteger(lhs.type) ? constAsI64(lhs) : static_cast<int32_t>(lhs.constValue);
                    rhs.constValue += static_cast<uint32_t>(offset * typeSizeBytes(*rhs.type.pointee));
                    lhs = rhs;
                } else if (!add && isPointer(lhs.type) && isPointer(rhs.type)) {
                    int32_t bytes = static_cast<int32_t>(lhs.constValue - rhs.constValue);
                    lhs = makeConstExpr(static_cast<uint32_t>(bytes / static_cast<int32_t>(typeSizeBytes(*lhs.type.pointee))), makeType(TypeKind::Int));
                } else error(cur(), "invalid pointer constant arithmetic");
            } else {
                lhs = emitBinaryArithmetic(lhs, rhs, add ? OP_ADD : OP_SUB, add ? OP_ADDF : OP_SUBF, add ? OP_ADD : OP_SUB, true);
            }
        }
        return lhs;
    }

    Expr parseConstShift() {
        Expr lhs = parseConstAdditive();
        for (;;) {
            if (match("<<")) lhs = emitShift(lhs, parseConstAdditive(), true);
            else if (match(">>")) lhs = emitShift(lhs, parseConstAdditive(), false);
            else break;
        }
        return lhs;
    }

    Expr parseConstRelational() {
        Expr lhs = parseConstShift();
        for (;;) {
            CmpOp op;
            if (match("<")) op = CMP_LT;
            else if (match(">")) op = CMP_GT;
            else if (match("<=")) op = CMP_LE;
            else if (match(">=")) op = CMP_GE;
            else break;
            emitCompareToBool(op, lhs, parseConstShift());
        }
        return lhs;
    }

    Expr parseConstEquality() {
        Expr lhs = parseConstRelational();
        for (;;) {
            CmpOp op;
            if (match("==")) op = CMP_EQ;
            else if (match("!=")) op = CMP_NE;
            else break;
            emitCompareToBool(op, lhs, parseConstRelational());
        }
        return lhs;
    }

    Expr parseConstBitwiseAnd() {
        Expr lhs = parseConstEquality();
        while (match("&")) lhs = emitBitwise(lhs, parseConstEquality(), "&");
        return lhs;
    }

    Expr parseConstBitwiseXor() {
        Expr lhs = parseConstBitwiseAnd();
        while (match("^")) lhs = emitBitwise(lhs, parseConstBitwiseAnd(), "^");
        return lhs;
    }

    Expr parseConstBitwiseOr() {
        Expr lhs = parseConstBitwiseXor();
        while (match("|")) lhs = emitBitwise(lhs, parseConstBitwiseXor(), "|");
        return lhs;
    }

    Expr parseConstLogicalAnd() {
        Expr lhs = parseConstBitwiseOr();
        while (match("&&")) {
            Expr rhs = parseConstBitwiseOr();
            lhs = makeConstExpr(constTruthyValue(lhs) && constTruthyValue(rhs), makeType(TypeKind::Int));
        }
        return lhs;
    }

    Expr parseConstLogicalOr() {
        Expr lhs = parseConstLogicalAnd();
        while (match("||")) {
            Expr rhs = parseConstLogicalAnd();
            lhs = makeConstExpr(constTruthyValue(lhs) || constTruthyValue(rhs), makeType(TypeKind::Int));
        }
        return lhs;
    }

    Expr parseConstConditional() {
        Expr cond = parseConstLogicalOr();
        if (!match("?")) return cond;
        Expr whenTrue = parseConstConditional();
        expect(":");
        Expr whenFalse = parseConstConditional();
        CType resultType;
        bool trueNull = isInteger(whenTrue.type) && constIsZero(whenTrue);
        bool falseNull = isInteger(whenFalse.type) && constIsZero(whenFalse);
        if (isNumeric(whenTrue.type) && isNumeric(whenFalse.type)) resultType = commonArithmeticType(whenTrue.type, whenFalse.type);
        else if (isPointer(whenTrue.type) && falseNull) resultType = whenTrue.type;
        else if (isPointer(whenFalse.type) && trueNull) resultType = whenFalse.type;
        else if (isPointer(whenTrue.type) && isPointer(whenFalse.type)) resultType = whenTrue.type;
        else error(cur(), "incompatible constant conditional operands");
        return convertExpr(constTruthyValue(cond) ? whenTrue : whenFalse, resultType);
    }

    Expr parseConstantExpression() {
        Expr value = parseConstConditional();
        if (!isPlainConst(value)) error(cur(), "expression is not a compile-time constant");
        return value;
    }

    Expr parseGlobalConstExpr(const CType& target) {
        if (isFunctionPointerType(target)) {
            size_t savedPos = pos_;
            match("&");
            if (cur().kind == TokKind::Ident) {
                Token nameToken = cur();
                std::string name = expectIdent();
                auto function = functions_.find(name);
                if (function != functions_.end() && function->second.signatureKnown) {
                    CType functionType = makeFunctionType(function->second.returnType,
                                                          function->second.paramTypes,
                                                          function->second.isVariadic);
                    if (!target.pointee || !sameType(*target.pointee, functionType)) {
                        error(nameToken, "function address initializer has incompatible type: " + name);
                    }
                    Expr value = makeConstExpr(0u, target);
                    value.constLabel = functionLabel(name);
                    hasIndirectCall_ = true;
                    return value;
                }
            }
            pos_ = savedPos;
        }
        Expr value = parseConstantExpression();
        if (target.kind == TypeKind::Float || target.kind == TypeKind::Double ||
            isInteger(target) || isPointer(target)) return convertExpr(value, target);
        error(cur(), "global initializer is not supported for " + typeName(target));
    }

    /* Legacy single-literal parser retained below only as documentation of the
       old accepted subset. */
    Expr parseGlobalConstExprLegacy(const CType& target) {
        bool neg = false;
        if (match("+")) {
        } else if (match("-")) {
            neg = true;
        }

        if (cur().text == "true" || cur().text == "false") {
            uint32_t v = cur().text == "true" ? 1u : 0u;
            if (neg) error(cur(), "cannot negate a bool constant");
            pos_++;
            Expr e = makeConstExpr(v, makeBoolType());
            if (target.kind == TypeKind::Float || target.kind == TypeKind::Double || isInteger(target) || isPointer(target)) return convertExpr(e, target);
            error(cur(), "global initializer is not supported for " + typeName(target));
        }

        if (cur().kind != TokKind::Number) error(cur(), "global initializer must be a numeric constant");
        Token t = cur();
        pos_++;

        Expr e;
        if (t.numKind == NumKind::Double) {
            double d = neg ? -t.dvalue : t.dvalue;
            e = makeConstExpr64(doubleBits(d), makeType(TypeKind::Double));
        } else if (t.numKind == NumKind::Float) {
            float f = neg ? -t.fvalue : t.fvalue;
            e = makeConstExpr(floatBits(f), makeType(TypeKind::Float));
        } else {
            CType literalType = t.numKind == NumKind::UInt
                ? (t.literalBits == 64 ? makeIntType(64, true) : makeType(TypeKind::UInt))
                : (t.literalBits == 64 ? makeIntType(64, false) : makeType(TypeKind::Int));
            uint64_t raw = t.u64value;
            if (neg) raw = 0ull - raw;
            e = isWideInteger(literalType)
                ? makeConstExpr64(raw, literalType)
                : makeConstExpr(static_cast<uint32_t>(raw), literalType);
        }
        if (target.kind == TypeKind::Float || target.kind == TypeKind::Double || isInteger(target) || isPointer(target)) return convertExpr(e, target);
        error(cur(), "global initializer is not supported for " + typeName(target));
    }

    uint32_t parseGlobalConstValue(const CType& target) {
        Expr e = parseGlobalConstExpr(target);
        if (!isPlainConst(e)) error(cur(), "global initializer must be a constant");
        if (isWideScalar(target)) error(cur(), "internal error: 64-bit global initializer used as a single word");
        return e.constValue;
    }

    void writeGlobalConstWords(GlobalInit& init, uint32_t wordIndex, Expr e, const CType& target) {
        std::vector<uint32_t>& words = init.words;
        if (!isPlainConst(e)) error(cur(), "global initializer must be a constant");
        if (!e.constLabel.empty()) {
            if (!isPointer(target) || wordIndex >= words.size()) {
                error(cur(), "function address initializer requires pointer storage");
            }
            words[wordIndex] = 0u;
            init.labelWords[wordIndex] = e.constLabel;
            return;
        }
        if (isWideScalar(target)) {
            if (wordIndex + 1 >= words.size()) error(cur(), "internal error: 64-bit global initializer out of range");
            words[wordIndex] = e.constHigh;
            words[wordIndex + 1] = e.constValue;
        } else {
            if (wordIndex >= words.size()) error(cur(), "internal error: global initializer out of range");
            words[wordIndex] = packConstInLane0(e.constValue, target);
        }
    }

    void writePackedGlobalAtByteOffset(std::vector<uint32_t>& words, uint32_t byteOffset,
                                       uint32_t value, const CType& type) {
        if (!isPackedElementType(type)) error(cur(), "internal error: byte-packed initializer has non-packed type");
        uint32_t bytes = typeSizeBytes(type);
        if (bytes == 2u && (byteOffset & 1u) != 0u) error(cur(), "unaligned 16-bit array initializer");
        uint32_t wordIndex = byteOffset / 4u;
        uint32_t byteInWord = byteOffset & 3u;
        if (wordIndex >= words.size() || byteInWord + bytes > 4u) {
            error(cur(), "internal error: packed global initializer out of range");
        }
        uint32_t shift = (4u - byteInWord - bytes) * 8u;
        uint32_t mask = intMask(type) << shift;
        words[wordIndex] = (words[wordIndex] & ~mask) |
                           ((truncateConstToType(value, type) << shift) & mask);
    }

    uint32_t inferredStringArrayLength() {
        if (cur().kind != TokKind::String) {
            error(cur(), "array length may be omitted only for a char array initialized by a string literal");
        }
        uint64_t bytes = 0;
        for (size_t p = pos_; p < toks_.size() && toks_[p].kind == TokKind::String; ++p) {
            bytes += toks_[p].stringValue.size();
        }
        if (bytes >= 1000000u) {
            error(cur(), "inferred string array length is too large");
        }
        return static_cast<uint32_t>(bytes) + 1u;
    }

    uint32_t inferredArrayLength(const CType& elementType) {
        if (cur().kind == TokKind::String) {
            if (!elementType.isChar) error(cur(), "string literal initializer requires a char array");
            return inferredStringArrayLength();
        }
        if (cur().text != "{") {
            error(cur(), "array with omitted length requires a braced or string initializer");
        }
        size_t p = pos_ + 1;
        int braceDepth = 1;
        int parenDepth = 0;
        int bracketDepth = 0;
        uint32_t count = 0;
        bool hasElement = false;
        while (p < toks_.size()) {
            const std::string& token = toks_[p].text;
            if (token == "{" ) {
                ++braceDepth;
                hasElement = true;
            } else if (token == "}") {
                if (braceDepth == 1) {
                    if (hasElement) ++count;
                    if (count == 0) error(toks_[p], "inferred array initializer cannot be empty");
                    return count;
                }
                --braceDepth;
            } else if (token == "(") ++parenDepth;
            else if (token == ")") --parenDepth;
            else if (token == "[") ++bracketDepth;
            else if (token == "]") --bracketDepth;
            else if (token == "," && braceDepth == 1 && parenDepth == 0 && bracketDepth == 0) {
                if (hasElement) {
                    ++count;
                    hasElement = false;
                }
            } else if (braceDepth == 1) {
                hasElement = true;
            }
            ++p;
        }
        error(cur(), "unterminated inferred array initializer");
    }

    std::string consumeConcatenatedStringLiteral() {
        if (cur().kind != TokKind::String) error(cur(), "expected string literal");
        std::string value;
        while (cur().kind == TokKind::String) {
            value += cur().stringValue;
            pos_++;
        }
        return value;
    }

    std::string expectCharArrayStringInitializer(const CType& elemType, uint32_t length) {
        if (!elemType.isChar) error(cur(), "string literal initializer requires a char array");
        std::string value = consumeConcatenatedStringLiteral();
        if (value.size() > length) {
            error(cur(), "string literal has more characters than the declared char array length");
        }
        return value;
    }

    void parseGlobalStringArrayInitializer(GlobalInit& init, const CType& elemType, uint32_t length) {
        parseGlobalStringArrayInitializerAt(init, 0, elemType, length);
    }

    void parseGlobalStringArrayInitializerAt(GlobalInit& init, uint32_t baseByte,
                                             const CType& elemType, uint32_t length) {
        std::vector<uint32_t>& words = init.words;
        std::string value = expectCharArrayStringInitializer(elemType, length);
        for (uint32_t index = 0; index < value.size(); ++index) {
            uint32_t byte = static_cast<unsigned char>(value[index]);
            writePackedGlobalAtByteOffset(words, baseByte + index, byte, elemType);
        }
    }

    Expr makeStringLiteralExpr(const Token& token, const std::string& value) {
        std::string storageName;
        auto existing = stringLiteralGlobals_.find(value);
        if (existing != stringLiteralGlobals_.end()) {
            storageName = existing->second;
        } else {
            storageName = "__vmcc_string_" + std::to_string(stringLiteralCounter_++);
            uint32_t length = static_cast<uint32_t>(value.size()) + 1u;
            allocGlobal(token, storageName, makeCharType(), length, true, false);
            GlobalInit& init = lastGlobalInit();
            for (uint32_t index = 0; index < value.size(); ++index) {
                uint32_t wordIndex = index / packedElementsPerWord(makeCharType());
                init.words[wordIndex] = packConstArrayElement(
                    init.words[wordIndex], index, static_cast<unsigned char>(value[index]), makeCharType());
            }
            stringLiteralGlobals_[value] = storageName;
        }
        const VarInfo& var = globals_.at(storageName);
        int address = allocTemp();
        out_.emitMovI(address, var.globalAddr);
        Expr result;
        result.type = makeCharType();
        result.isLValue = true;
        result.lvalue = LValue{address, result.type, true, var.length, AddressMode::Word,
                               true, var.globalAddr};
        return result;
    }

    Expr parseGlobalConstInitializerExpr(const CType& target) {
        bool braced = match("{");
        Expr value = parseGlobalConstExpr(target);
        if (braced) {
            if (match(",")) {
                if (!match("}")) error(cur(), "scalar initializer has too many values");
            } else {
                expect("}");
            }
        }
        return value;
    }

    uint32_t parseGlobalConstInitializerValue(const CType& target) {
        Expr e = parseGlobalConstInitializerExpr(target);
        if (!isPlainConst(e)) error(cur(), "global initializer must be a constant");
        if (isWideScalar(target)) error(cur(), "internal error: 64-bit global initializer used as a single word");
        return e.constValue;
    }

    void parseGlobalFieldInitializer(GlobalInit& init, uint32_t baseByte,
                                     const FieldInfo& field, const std::string& name) {
        std::vector<uint32_t>& words = init.words;
        uint32_t fieldByte = baseByte + field.offset * 4u;
        uint32_t wordIndex = fieldByte / 4u;
        if (field.isBitField) {
            if (wordIndex >= words.size()) error(cur(), "internal error: global bit-field initializer out of range");
            uint32_t value = parseGlobalConstInitializerValue(field.type);
            uint32_t valueMask = field.bitWidth == 32 ? 0xFFFFFFFFu : ((1u << field.bitWidth) - 1u);
            uint32_t fieldMask = valueMask << field.bitOffset;
            words[wordIndex] = (words[wordIndex] & ~fieldMask) |
                               ((value & valueMask) << field.bitOffset);
            return;
        }
        if (!field.isArray && isPackedElementType(field.type)) {
            if (wordIndex >= words.size()) error(cur(), "internal error: global field initializer out of range");
            uint32_t value = parseGlobalConstInitializerValue(field.type);
            if (field.wordReserved) {
                words[wordIndex] = truncateConstToType(value, field.type);
            } else {
                writePackedGlobalAtByteOffset(words, fieldByte + field.byteOffset, value, field.type);
            }
            return;
        }
        parseGlobalInitializerToWords(init, fieldByte, field.type, field.isArray, field.length, name);
    }

    void parseGlobalInitializerToWords(GlobalInit& init, uint32_t baseByte,
                                       const CType& type, bool isArray, uint32_t length,
                                       const std::string& name) {
        std::vector<uint32_t>& words = init.words;
        if (isArray) {
            if (cur().kind == TokKind::String) {
                parseGlobalStringArrayInitializerAt(init, baseByte, type, length);
                return;
            }

            expect("{");
            uint32_t index = 0;
            if (match("}")) return;
            for (;;) {
                if (index >= length) error(cur(), "global array initializer has more elements than declared length: " + name);
                if (isPackedElementType(type)) {
                    uint64_t byteOffset = static_cast<uint64_t>(baseByte) +
                                          static_cast<uint64_t>(index) * typeSizeBytes(type);
                    if (byteOffset > std::numeric_limits<uint32_t>::max()) error(cur(), "global array initializer address overflow");
                    writePackedGlobalAtByteOffset(words, static_cast<uint32_t>(byteOffset),
                                                  parseGlobalConstInitializerValue(type), type);
                } else if (isArrayType(type)) {
                    if (!type.pointee) error(cur(), "invalid nested array type");
                    uint64_t byteOffset = static_cast<uint64_t>(baseByte) +
                                          static_cast<uint64_t>(index) * typeSizeBytes(type);
                    if (byteOffset > std::numeric_limits<uint32_t>::max()) error(cur(), "global array initializer address overflow");
                    parseGlobalInitializerToWords(init, static_cast<uint32_t>(byteOffset),
                                                  *type.pointee, true, type.arrayLength, name);
                } else {
                    uint64_t byteOffset = static_cast<uint64_t>(baseByte) +
                                          static_cast<uint64_t>(index) * typeSizeBytes(type);
                    if (byteOffset > std::numeric_limits<uint32_t>::max()) error(cur(), "global array initializer address overflow");
                    parseGlobalInitializerToWords(init, static_cast<uint32_t>(byteOffset), type, false, 1, name);
                }
                index++;
                if (match("}")) return;
                expect(",");
                if (match("}")) return;
            }
        }

        if (isAggregate(type)) {
            if (cur().text != "{") error(cur(), "aggregate global initializer requires braces");
            const AggregateInfo& ag = findAggregate(type);
            expect("{");
            if (match("}")) return;
            uint32_t fieldIndex = 0;
            uint32_t initializedFields = 0;
            for (;;) {
                const FieldInfo* field = nullptr;
                if (match(".")) {
                    Token fieldToken = cur();
                    std::string fieldName = expectIdent();
                    auto found = ag.fieldByName.find(fieldName);
                    if (found == ag.fieldByName.end()) error(fieldToken, "unknown designated field: " + fieldName);
                    fieldIndex = static_cast<uint32_t>(found->second + 1u);
                    field = &ag.fields[found->second];
                    expect("=");
                } else {
                    if (fieldIndex >= ag.fields.size()) error(cur(), "aggregate initializer has too many fields");
                    field = &ag.fields[fieldIndex++];
                }
                if (ag.isUnion && initializedFields != 0) error(cur(), "union initializer has too many fields");
                ++initializedFields;
                parseGlobalFieldInitializer(init, baseByte, *field, name);
                if (match("}")) return;
                expect(",");
                if (match("}")) return;
            }
        }

        if ((baseByte & 3u) != 0u) error(cur(), "unaligned global initializer");
        writeGlobalConstWords(init, baseByte / 4u, parseGlobalConstInitializerExpr(type), type);
    }

    void parseGlobalArrayInitializer(GlobalInit& init, const CType& elemType, uint32_t length) {
        parseGlobalInitializerToWords(init, 0, elemType, true, length, init.name);
    }

    void parseOneGlobalDeclarator(bool isExtern, bool wordReserved, CType t,
                                  const Token& nameToken, const std::string& name) {
        ArrayShape array = parseArrayShape(t, true);
        if (array.isArray) {
            t = array.elementType;
            bool inferLength = array.inferredOuter;
            bool hasKnownLength = !inferLength;
            uint32_t length = array.outerLength;

            bool hasInitializer = cur().text == "=";
            if (isExtern && !hasInitializer) {
                declareExternGlobal(nameToken, name, t, length, true, hasKnownLength, wordReserved);
                return;
            }

            if (inferLength) {
                expect("=");
                length = inferredArrayLength(t);
                hasKnownLength = true;
            }
            allocGlobal(nameToken, name, t, length, true, wordReserved);
            GlobalInit& init = lastGlobalInit();
            if (inferLength) {
                if (cur().kind == TokKind::String) parseGlobalStringArrayInitializer(init, t, length);
                else parseGlobalArrayInitializer(init, t, length);
            } else if (match("=")) {
                if (cur().kind == TokKind::String) parseGlobalStringArrayInitializer(init, t, length);
                else parseGlobalArrayInitializer(init, t, length);
            }
            return;
        }

        bool hasInitializer = cur().text == "=";
        if (isExtern && !hasInitializer) {
            declareExternGlobal(nameToken, name, t, 1, false, true, wordReserved);
            return;
        }

        allocGlobal(nameToken, name, t, 1, false, wordReserved);
        GlobalInit& init = lastGlobalInit();
        if (match("=")) {
            const VarInfo& v = globals_.at(name);
            if (isPackedElementType(t)) {
                uint32_t value = parseGlobalConstInitializerValue(t);
                if (v.compactScalar) {
                    uint32_t index = v.byteOffset / typeSizeBytes(t);
                    init.words[0] = packConstArrayElement(init.words[0], index, value, t);
                } else if (v.wordReserved) {
                    init.words[0] = truncateConstToType(value, t);
                } else {
                    init.words[0] = packConstInLane0(value, t);
                }
            } else {
                parseGlobalInitializerToWords(init, 0, t, false, 1, name);
            }
        }
    }

    void parseGlobalDeclaration() {
        bool isExtern = match("extern");
        bool isStatic = !isExtern && match("static");
        (void)isStatic; // File-scope static has internal linkage; this compiler emits one translation unit.
        bool wordReserved = match("__vmcc_word");
        CType t = parseType(false);
        for (;;) {
            Token nameToken = cur();
            std::string name;
            CType declaredType = t;
            if (cur().text == "(" && cur(1).text == "*") {
                ParenthesizedPointerDeclarator declarator = parseParenthesizedPointerDeclarator(t, true);
                nameToken = declarator.nameToken;
                name = declarator.name;
                declaredType = declarator.type;
            } else {
                declaredType = parsePointerDeclaratorPrefix(declaredType);
                nameToken = cur();
                name = expectIdent();
            }
            parseOneGlobalDeclarator(isExtern, wordReserved, declaredType, nameToken, name);
            if (!match(",")) break;
        }
        expect(";");
    }

    void parseUserLabel() {
        std::string name = expectIdent();
        expect(":");
        out_.markLabel(userLabel(name));
        if (cur().text == "}" || cur().text == "case" || cur().text == "default") return;
        parseStatement();
    }

    void parseGoto() {
        expect("goto");
        if (cur().kind != TokKind::Ident) error(cur(), "goto requires a label name");
        std::string name = expectIdent();
        out_.emitJmp(userLabel(name));
        expect(";");
    }

    void emitGlobalInitializers() {
        // VM variable memory is expected to start cleared for a freshly loaded
        // program. Emitting STORE 0 for every uninitialised global word makes
        // large programs generate megabytes of startup bytecode and can expose
        // VM/loader PC handling limits. Only materialise non-zero global
        // initialiser words; explicit zero initialisers use the default zeroed
        // VM memory state.
        std::map<uint32_t, uint32_t> initialWords;
        for (const GlobalInit& init : globalInits_) {
            for (uint32_t i = 0; i < init.slots; ++i) {
                initialWords[init.addr + i] |= init.words[i];
            }
        }

        bool scratchKnown = false;
        uint32_t scratchValue = 0;
        for (const auto& entry : initialWords) {
            uint32_t value = entry.second;
            if (value == 0u) continue;
            if (!scratchKnown || scratchValue != value) {
                out_.emitMovI(REG_SCRATCH, value);
                scratchKnown = true;
                scratchValue = value;
            }
            out_.emitStoreAbs(REG_SCRATCH, entry.first);
        }
        for (const GlobalInit& init : globalInits_) {
            for (const auto& relocation : init.labelWords) {
                out_.emitMovILabel(REG_SCRATCH, relocation.second);
                out_.emitStoreAbs(REG_SCRATCH, init.addr + relocation.first);
            }
        }
    }

    void bindStaticLocal(const Token& nameToken, const std::string& name, const CType& type,
                         uint32_t length, bool isArray, bool wordReserved) {
        LocalScope& scope = currentLocalScope();
        if (scope.vars.count(name)) error(nameToken, "variable already declared in this scope: " + name);
        std::string storageName = "__vmcc_static_" + currentFunction_ + "_" +
                                  std::to_string(staticLocalCounter_++) + "_" + name;
        allocGlobal(nameToken, storageName, type, length, isArray, wordReserved);
        scope.vars[name] = globals_.at(storageName);
    }

    void parseOneStaticLocalDeclarator(const Token& nameToken, const std::string& name,
                                       CType type, bool wordReserved) {
        ArrayShape array = parseArrayShape(type, true);
        if (array.isArray) {
            type = array.elementType;
            bool inferLength = array.inferredOuter;
            uint32_t length = array.outerLength;
            if (inferLength) {
                expect("=");
                length = inferredArrayLength(type);
            }
            bindStaticLocal(nameToken, name, type, length, true, wordReserved);
            GlobalInit& init = lastGlobalInit();
            if (inferLength) {
                if (cur().kind == TokKind::String) parseGlobalStringArrayInitializer(init, type, length);
                else parseGlobalArrayInitializer(init, type, length);
            }
            else if (match("=")) {
                if (cur().kind == TokKind::String) parseGlobalStringArrayInitializer(init, type, length);
                else parseGlobalArrayInitializer(init, type, length);
            }
            return;
        }

        bindStaticLocal(nameToken, name, type, 1, false, wordReserved);
        GlobalInit& init = lastGlobalInit();
        if (match("=")) {
            const VarInfo& var = currentLocalScope().vars.at(name);
            if (isPackedElementType(type)) {
                uint32_t value = parseGlobalConstInitializerValue(type);
                if (var.compactScalar) {
                    uint32_t index = var.byteOffset / typeSizeBytes(type);
                    init.words[0] = packConstArrayElement(init.words[0], index, value, type);
                } else if (var.wordReserved) init.words[0] = truncateConstToType(value, type);
                else init.words[0] = packConstInLane0(value, type);
            } else {
                parseGlobalInitializerToWords(init, 0, type, false, 1, name);
            }
        }
    }

    void parseOneLocalDeclarator(CType t, bool wordReserved, const std::string& name) {
        ArrayShape array = parseArrayShape(t, true);
        if (array.isArray) {
            t = array.elementType;
            bool inferLength = array.inferredOuter;
            uint32_t length = array.outerLength;
            if (inferLength) {
                expect("=");
                length = inferredArrayLength(t);
            }
            uint32_t offset = allocVar(name, t, length, true, wordReserved);

            bool hasInitializer = inferLength;
            if (!inferLength && match("=")) hasInitializer = true;
            if (hasInitializer) {
                emitZeroSlots(offset, storageSlots(t, length, true));
                parseLocalInitializerAt(offset, t, true, length);
            } else {
                emitZeroSlots(offset, storageSlots(t, length, true));
            }
            return;
        }

        uint32_t offset = allocVar(name, t, 1, false, wordReserved);
        if (isPackedElementType(t)) {
            Expr target = makeVarExpr(name);
            if (match("=")) {
                parseRuntimeScalarInitializer(target.lvalue);
            } else {
                Expr stored = emitStoreLValue(target.lvalue, makeConstExpr(0u, t));
                freeExpr(stored);
            }
            freeLValue(target.lvalue);
            return;
        }
        if (match("=")) {
            if (isPackedElementType(t) || isAggregate(t)) emitZeroSlots(offset, storageSlots(t, 1, false));
            parseLocalInitializerAt(offset, t, false, 1);
        } else {
            emitZeroSlots(offset, storageSlots(t, 1, false));
        }
    }

    void parseDeclaration() {
        bool isStatic = match("static");
        bool wordReserved = match("__vmcc_word");
        CType t = parseType(false);
        for (;;) {
            Token nameToken = cur();
            std::string name;
            CType declaredType = t;
            if (cur().text == "(" && cur(1).text == "*") {
                ParenthesizedPointerDeclarator declarator = parseParenthesizedPointerDeclarator(t, true);
                nameToken = declarator.nameToken;
                name = declarator.name;
                declaredType = declarator.type;
            } else {
                declaredType = parsePointerDeclaratorPrefix(declaredType);
                nameToken = cur();
                name = expectIdent();
            }
            if (isStatic) parseOneStaticLocalDeclarator(nameToken, name, declaredType, wordReserved);
            else parseOneLocalDeclarator(declaredType, wordReserved, name);
            if (!match(",")) break;
        }
        expect(";");
    }

    uint32_t parseArrayLengthLiteral() {
        Expr length = parseConstantExpression();
        if (!isInteger(length.type)) error(cur(), "array length must be an integer constant expression");
        uint64_t raw = constAsU64(length);
        if (length.type.kind == TypeKind::Int && constAsI64(length) <= 0) error(cur(), "array length must be greater than zero");
        if (raw > std::numeric_limits<uint32_t>::max()) error(cur(), "array length is too large");
        uint32_t n = static_cast<uint32_t>(raw);
        if (n == 0) error(cur(), "array length must be greater than zero");
        if (n > 1000000u) error(cur(), "array length is too large");
        return n;
    }

    void parseAssignmentStatement() {
        Expr r = parseExpression();
        freeExpr(r);
        expect(";");
    }

    void parseAssignmentNoSemicolon() {
        Expr r = parseExpression();
        freeExpr(r);
    }

    Expr emitCompound(Expr lhs, const std::string& op, Expr rhs) {
        if (op == "+") return emitBinaryArithmetic(lhs, rhs, OP_ADD, OP_ADDF, OP_ADD, true);
        if (op == "-") return emitBinaryArithmetic(lhs, rhs, OP_SUB, OP_SUBF, OP_SUB, true);
        if (op == "*") return emitBinaryArithmetic(lhs, rhs, OP_MUL, OP_MULF, OP_MUL, true);
        if (op == "/") return emitDiv(lhs, rhs);
        if (op == "%") return emitMod(lhs, rhs);
        if (op == "&" || op == "|" || op == "^") return emitBitwise(lhs, rhs, op);
        if (op == "<<") return emitShift(lhs, rhs, true);
        if (op == ">>") return emitShift(lhs, rhs, false);
        error(cur(), "unsupported compound assignment operator");
    }

    void parseIf() {
        expect("if");
        expect("(");
        Expr cond = emitTruthy(parseExpression());
        cond = ensureRValue(cond);
        expect(")");

        std::string elseLabel = newLabel("else");
        std::string endLabel = newLabel("endif");
        out_.emitJmpZ(cond.reg, elseLabel);
        freeExpr(cond);

        parseScopedStatement();
        if (match("else")) {
            out_.emitJmp(endLabel);
            out_.markLabel(elseLabel);
            parseScopedStatement();
            out_.markLabel(endLabel);
        } else {
            out_.markLabel(elseLabel);
        }
    }

    void parseWhile() {
        expect("while");
        std::string startLabel = newLabel("while_start");
        std::string endLabel = newLabel("while_end");
        out_.markLabel(startLabel);

        expect("(");
        Expr cond = emitTruthy(parseExpression());
        cond = ensureRValue(cond);
        expect(")");
        out_.emitJmpZ(cond.reg, endLabel);
        freeExpr(cond);

        continueLabels_.push_back(startLabel);
        breakLabels_.push_back(endLabel);
        parseScopedStatement();
        breakLabels_.pop_back();
        continueLabels_.pop_back();

        out_.emitJmp(startLabel);
        out_.markLabel(endLabel);
    }

    void parseDoWhile() {
        expect("do");
        std::string startLabel = newLabel("do_start");
        std::string condLabel = newLabel("do_cond");
        std::string endLabel = newLabel("do_end");

        out_.markLabel(startLabel);
        continueLabels_.push_back(condLabel);
        breakLabels_.push_back(endLabel);
        parseScopedStatement();
        breakLabels_.pop_back();
        continueLabels_.pop_back();

        out_.markLabel(condLabel);
        expect("while");
        expect("(");
        Expr cond = emitTruthy(parseExpression());
        cond = ensureRValue(cond);
        expect(")");
        expect(";");
        out_.emitJmpNZ(cond.reg, startLabel);
        freeExpr(cond);
        out_.markLabel(endLabel);
    }

    CType switchCompareType(const CType& selectorType) const {
        if (isPointer(selectorType)) return makeType(TypeKind::UInt);
        if (!isInteger(selectorType)) throw CompileError("switch expression must be integer or pointer");
        if (isWideInteger(selectorType)) throw CompileError("switch on 64-bit integer values is not implemented yet");
        return selectorType.kind == TypeKind::UInt ? makeType(TypeKind::UInt) : makeType(TypeKind::Int);
    }

    size_t skipBalancedTokens(size_t p, const std::string& open, const std::string& close) const {
        if (p >= toks_.size() || toks_[p].text != open) return p;
        int depth = 0;
        for (; p < toks_.size(); ++p) {
            if (toks_[p].text == open) depth++;
            else if (toks_[p].text == close) {
                depth--;
                if (depth == 0) return p + 1;
            }
        }
        return p;
    }

    size_t skipStatementTokens(size_t p) const {
        if (p >= toks_.size()) return p;
        if (toks_[p].text == "{") return skipBalancedTokens(p, "{", "}");

        int parenDepth = 0;
        int bracketDepth = 0;
        int braceDepth = 0;
        for (; p < toks_.size(); ++p) {
            const std::string& text = toks_[p].text;
            if (text == "(") parenDepth++;
            else if (text == ")") parenDepth--;
            else if (text == "[") bracketDepth++;
            else if (text == "]") bracketDepth--;
            else if (text == "{") braceDepth++;
            else if (text == "}") {
                if (parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) return p;
                braceDepth--;
            } else if (text == ";" && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) {
                return p + 1;
            }
        }
        return p;
    }

    size_t skipNestedSwitchTokens(size_t p) const {
        if (p >= toks_.size() || toks_[p].text != "switch") return p;
        p++;
        if (p < toks_.size() && toks_[p].text == "(") p = skipBalancedTokens(p, "(", ")");
        return skipStatementTokens(p);
    }

    uint32_t parseCaseConstAt(size_t& p, const CType& compareType) {
        size_t savedPos = pos_;
        pos_ = p;
        uint32_t value = parseGlobalConstValue(compareType);
        expect(":");
        p = pos_;
        pos_ = savedPos;
        return value;
    }

    SwitchContext scanSwitchCases(size_t bodyStart, const CType& compareType) {
        if (bodyStart >= toks_.size() || toks_[bodyStart].text != "{") {
            error(cur(), "switch body must be a compound block");
        }

        SwitchContext ctx;
        ctx.compareType = compareType;
        ctx.endLabel = newLabel("switch_end");
        int braceDepth = 1;
        size_t p = bodyStart + 1;
        while (p < toks_.size() && braceDepth > 0) {
            const std::string& text = toks_[p].text;
            if (text == "switch") {
                p = skipNestedSwitchTokens(p);
                continue;
            }
            if (text == "{") {
                braceDepth++;
                p++;
                continue;
            }
            if (text == "}") {
                braceDepth--;
                p++;
                continue;
            }
            if (text == "case") {
                Token caseToken = toks_[p];
                size_t q = p + 1;
                uint32_t value = parseCaseConstAt(q, compareType);
                if (ctx.labelByValue.count(value)) error(caseToken, "duplicate switch case value");
                std::string label = newLabel("switch_case");
                ctx.cases.push_back(SwitchCaseInfo{value, label});
                ctx.labelByValue[value] = label;
                p = q;
                continue;
            }
            if (text == "default") {
                if (ctx.hasDefault) error(toks_[p], "duplicate default label in switch");
                size_t q = p + 1;
                if (q >= toks_.size() || toks_[q].text != ":") error(toks_[p], "expected ':' after default");
                ctx.hasDefault = true;
                ctx.defaultLabel = newLabel("switch_default");
                p = q + 1;
                continue;
            }
            p++;
        }
        if (braceDepth != 0) error(toks_[bodyStart], "unterminated switch block");
        return ctx;
    }

    void parseSwitch() {
        expect("switch");
        expect("(");
        Expr selector = parseExpression();
        selector = ensureRValue(selector);
        expect(")");
        CType cmpType = switchCompareType(selector.type);
        selector = convertExpr(selector, cmpType);
        selector = ensureRValue(selector);

        SwitchContext ctx = scanSwitchCases(pos_, cmpType);
        int caseReg = allocTemp();
        for (const SwitchCaseInfo& c : ctx.cases) {
            out_.emitMovI(caseReg, c.value);
            out_.emitCmpRaw(cmpType, selector.reg, caseReg);
            out_.emitJmpNZ(REG_EQ_FLAG, c.label);
        }
        freeTemp(caseReg);
        out_.emitJmp(ctx.hasDefault ? ctx.defaultLabel : ctx.endLabel);
        freeExpr(selector);

        breakLabels_.push_back(ctx.endLabel);
        switchContexts_.push_back(ctx);
        parseBlock();
        switchContexts_.pop_back();
        breakLabels_.pop_back();
        out_.markLabel(ctx.endLabel);
    }

    void parseCaseLabel() {
        if (switchContexts_.empty()) error(cur(), "case label used outside switch");
        SwitchContext& ctx = switchContexts_.back();
        expect("case");
        uint32_t value = parseGlobalConstValue(ctx.compareType);
        expect(":");
        auto it = ctx.labelByValue.find(value);
        if (it == ctx.labelByValue.end()) error(cur(), "internal error: switch case was not scanned");
        out_.markLabel(it->second);
        if (cur().text == "}" || cur().text == "case" || cur().text == "default") return;
        parseStatement();
    }

    void parseDefaultLabel() {
        if (switchContexts_.empty()) error(cur(), "default label used outside switch");
        SwitchContext& ctx = switchContexts_.back();
        expect("default");
        expect(":");
        if (!ctx.hasDefault) error(cur(), "internal error: switch default was not scanned");
        out_.markLabel(ctx.defaultLabel);
        if (cur().text == "}" || cur().text == "case" || cur().text == "default") return;
        parseStatement();
    }

    void parseFor() {
        expect("for");
        expect("(");

        bool hasForScope = false;
        if (match(";")) {
        } else if (isDeclarationStart(cur())) {
            pushLocalScope();
            hasForScope = true;
            parseForDeclarationNoSemicolon();
            expect(";");
        } else {
            parseForClauseNoSemicolon();
            expect(";");
        }

        std::string condLabel = newLabel("for_cond");
        std::string updateLabel = newLabel("for_update");
        std::string bodyLabel = newLabel("for_body");
        std::string endLabel = newLabel("for_end");

        out_.markLabel(condLabel);

        if (!match(";")) {
            Expr cond = emitTruthy(parseExpression());
            cond = ensureRValue(cond);
            expect(";");
            out_.emitJmpZ(cond.reg, endLabel);
            freeExpr(cond);
        }

        out_.emitJmp(bodyLabel);

        out_.markLabel(updateLabel);
        if (!match(")")) {
            parseForClauseNoSemicolon();
            expect(")");
        }
        out_.emitJmp(condLabel);

        out_.markLabel(bodyLabel);
        continueLabels_.push_back(updateLabel);
        breakLabels_.push_back(endLabel);
        parseScopedStatement();
        breakLabels_.pop_back();
        continueLabels_.pop_back();

        out_.emitJmp(updateLabel);
        out_.markLabel(endLabel);
        if (hasForScope) popLocalScope();
    }

    void parseForDeclarationNoSemicolon() {
        bool wordReserved = match("__vmcc_word");
        CType baseType = parseType(false);
        for (;;) {
            CType declaredType = parsePointerDeclaratorPrefix(baseType);
            std::string name = expectIdent();
            parseOneLocalDeclarator(declaredType, wordReserved, name);
            if (!match(",")) break;
        }
    }

    void parseForClauseNoSemicolon() {
        Expr r = parseExpression();
        freeExpr(r);
    }

    void parseReturn() {
        expect("return");
        if (!match(";")) {
            if (isVoidType(currentReturnType_)) error(cur(), "void function cannot return a value");
            Expr r = parseExpression();
            r = convertExpr(r, currentReturnType_);
            if (isAggregate(currentReturnType_)) {
                r = requireAggregateExpr(r, currentReturnType_);
                int dst = emitHiddenReturnAddress();
                emitCopyWords(dst, r.lvalue.addrReg, typeSize(currentReturnType_));
                freeTemp(dst);
            } else {
                r = ensureRValue(r);
                if (isWideScalar(currentReturnType_)) {
                if (r.regHi < 0) error(cur(), "internal error: 64-bit return is missing high word");
                if (r.reg != REG_RET) out_.emitMov(r.reg, REG_RET);
                if (r.regHi != REG_RET_HI) out_.emitMov(r.regHi, REG_RET_HI);
                } else {
                    if (r.reg != REG_RET) out_.emitMov(r.reg, REG_RET);
                }
            }
            freeExpr(r);
            expect(";");
        } else if (!isVoidType(currentReturnType_)) {
            if (isAggregate(currentReturnType_)) {
                int dst = emitHiddenReturnAddress();
                emitZeroWordsAtAddress(dst, typeSize(currentReturnType_));
                freeTemp(dst);
            } else {
                out_.emitMovI(REG_RET, 0u);
                if (isWideScalar(currentReturnType_)) out_.emitMovI(REG_RET_HI, 0u);
            }
        }
        emitFunctionEpilogue();
        out_.emitRet();
    }

    void parseBreak() {
        expect("break");
        if (breakLabels_.empty()) error(cur(), "break used outside loop or switch");
        out_.emitJmp(breakLabels_.back());
        expect(";");
    }

    void parseContinue() {
        expect("continue");
        if (continueLabels_.empty()) error(cur(), "continue used outside loop");
        out_.emitJmp(continueLabels_.back());
        expect(";");
    }

    // ----- inline VM instruction escape hatch -----
    bool isExecInstrStatementAhead() const {
        return cur().kind == TokKind::Ident && cur().text == "exec_instr" &&
               (cur(1).text == "(" || cur(1).text == "volatile");
    }

    std::string expectStringLiteral(const char* what) {
        if (cur().kind != TokKind::String) error(cur(), std::string("expected ") + what);
        std::string value = cur().stringValue;
        pos_++;
        return value;
    }

    static bool constraintAllows(const std::string& constraint, char ch) {
        return constraint.find(ch) != std::string::npos;
    }

    void rejectWideInlineAsmOperand(const CType& type, const std::string& role) {
        if (isWideScalar(type)) error(cur(), "exec_instr " + role + " operands must fit in one VM register");
        if (isAggregate(type)) error(cur(), "exec_instr " + role + " operands cannot be structs or unions");
        if (isVoidType(type)) error(cur(), "exec_instr " + role + " operands cannot be void");
    }

    InlineAsmCOperand parseInlineAsmCOperand(bool outputSection) {
        InlineAsmCOperand op;
        op.constraint = expectStringLiteral("exec_instr operand constraint string");
        bool readWrite = !op.constraint.empty() && op.constraint[0] == '+';
        bool writeOnly = !op.constraint.empty() && op.constraint[0] == '=';
        bool allowsReg = constraintAllows(op.constraint, 'r');
        bool allowsImm = constraintAllows(op.constraint, 'i');

        if (outputSection) {
            if (!writeOnly && !readWrite) error(cur(), "exec_instr output constraint must start with '=' or '+'");
            if (!allowsReg) error(cur(), "exec_instr output operands currently require an r register constraint");
        } else if (!allowsReg && !allowsImm) {
            error(cur(), "exec_instr input constraint must contain 'r' or 'i'");
        }

        expect("(");
        if (outputSection) {
            Expr e = parseAssignment();
            expect(")");
            if (!e.isLValue || e.lvalue.isArray) error(cur(), "exec_instr output operand must be a scalar lvalue");
            if (e.lvalue.type.isConst) error(cur(), "exec_instr output operand cannot be const-qualified");
            rejectWideInlineAsmOperand(e.lvalue.type, "output");
            op.output = true;
            op.readWrite = readWrite;
            op.type = e.lvalue.type;
            op.lvalue = e.lvalue;
            op.hasLValue = true;
            op.reg = allocTemp();
            if (readWrite) {
                Expr loaded = emitLoadFromLValue(op.lvalue, op.reg);
                if (loaded.reg != op.reg || loaded.regHi >= 0) error(cur(), "internal exec_instr read/write output load failed");
            }
            return op;
        }

        Expr e = parseExpressionNoComma();
        expect(")");
        if (allowsImm && isPlainConst(e)) {
            if (isWideScalar(e.type)) error(cur(), "exec_instr immediate operands must fit in 32 bits");
            op.immediate = true;
            op.hasImmediateValue = true;
            op.immediateValue = e.constValue;
            op.type = e.type;
            return op;
        }
        if (!allowsReg) {
            freeExpr(e);
            error(cur(), "exec_instr input operand requires a compile-time constant for the i constraint");
        }

        e = ensureRValue(e);
        rejectWideInlineAsmOperand(e.type, "input");
        op.reg = e.reg;
        op.type = e.type;
        return op;
    }

    void parseInlineAsmCOperandList(std::vector<InlineAsmCOperand>& operands, bool outputSection) {
        if (cur().text == ":" || cur().text == ")") return;
        for (;;) {
            operands.push_back(parseInlineAsmCOperand(outputSection));
            if (!match(",")) break;
            if (cur().text == ":" || cur().text == ")") error(cur(), "trailing comma in exec_instr operand list");
        }
    }

    void parseInlineAsmClobbers() {
        if (cur().text == ")") return;
        for (;;) {
            if (cur().kind == TokKind::String || cur().kind == TokKind::Ident) pos_++;
            else error(cur(), "expected exec_instr clobber string");
            if (!match(",")) break;
            if (cur().text == ")") error(cur(), "trailing comma in exec_instr clobber list");
        }
    }

    std::vector<std::string> splitInlineAsmStatements(const std::string& text) {
        std::vector<std::string> lines;
        std::string current;
        for (char c : text) {
            if (c == ';' || c == '\n' || c == '\r') {
                std::string line = trimAscii(current);
                if (!line.empty()) lines.push_back(line);
                current.clear();
            } else {
                current.push_back(c);
            }
        }
        std::string line = trimAscii(current);
        if (!line.empty()) lines.push_back(line);
        return lines;
    }

    std::vector<std::string> tokenizeInlineAsmLine(const std::string& line) {
        std::string normalized;
        normalized.reserve(line.size());
        for (char c : line) normalized.push_back(c == ',' ? ' ' : c);
        std::istringstream ss(normalized);
        std::vector<std::string> toks;
        std::string tok;
        while (ss >> tok) toks.push_back(tok);
        return toks;
    }

    InlineAsmTemplateOperand parseInlineAsmTemplateOperand(const std::string& token) {
        InlineAsmTemplateOperand op;
        op.original = token;
        if (token.size() >= 2 && token[0] == '%' && std::isdigit(static_cast<unsigned char>(token[1]))) {
            uint32_t idx = 0;
            if (!parseUnsignedAutoBase(token.substr(1), idx)) {
                throw CompileError("exec_instr bad operand placeholder: " + token);
            }
            op.kind = InlineAsmTemplateOperand::Kind::Placeholder;
            op.index = static_cast<int>(idx);
            return op;
        }
        int reg = parseAsmRegisterName(token);
        if (reg >= 0) {
            op.kind = InlineAsmTemplateOperand::Kind::Register;
            op.reg = reg;
            return op;
        }
        uint32_t imm = 0;
        if (parseAsmIntegerToken(token, imm)) {
            op.kind = InlineAsmTemplateOperand::Kind::Immediate;
            op.immediate = imm;
            return op;
        }
        op.kind = InlineAsmTemplateOperand::Kind::Label;
        op.label = token;
        return op;
    }

    std::string inlineAsmPatchLabel(const InlineAsmInstrSpec& spec, const std::string& label) {
        if (label.empty()) throw CompileError("exec_instr empty label operand");
        if (spec.op == OP_CALL) return functionLabel(label);
        return userLabel(label);
    }

    void emitInlineAsmMovIPatch(int dst, const std::string& label) {
        out_.emitU8(OP_MOVI);
        out_.emitU8(static_cast<uint8_t>(dst));
        out_.emitAddrPatch(label);
    }

    uint32_t inlineAsmImmediateValue(const InlineAsmTemplateOperand& templ,
                                     const InlineAsmInstrSpec& spec,
                                     const std::vector<InlineAsmCOperand>& operands) {
        switch (templ.kind) {
            case InlineAsmTemplateOperand::Kind::Immediate:
                return templ.immediate;
            case InlineAsmTemplateOperand::Kind::Placeholder: {
                if (templ.index < 0 || static_cast<size_t>(templ.index) >= operands.size()) {
                    throw CompileError("exec_instr operand placeholder out of range: " + templ.original);
                }
                const InlineAsmCOperand& op = operands[static_cast<size_t>(templ.index)];
                if (!op.immediate || !op.hasImmediateValue) {
                    throw CompileError("exec_instr placeholder " + templ.original + " is not an immediate operand");
                }
                return op.immediateValue;
            }
            case InlineAsmTemplateOperand::Kind::Register:
                throw CompileError("exec_instr register " + templ.original + " cannot be encoded in an immediate field");
            case InlineAsmTemplateOperand::Kind::Label:
                if (spec.op == OP_CALL || spec.op == OP_JMP || spec.op == OP_JMPZ || spec.op == OP_JMPNZ) {
                    throw CompileError("internal exec_instr label operand should be patched directly");
                }
                throw CompileError("exec_instr label " + templ.original + " cannot be used in this immediate field");
        }
        throw CompileError("internal exec_instr immediate decode failed");
    }

    int inlineAsmRegisterValue(const InlineAsmTemplateOperand& templ,
                               const InlineAsmInstrSpec& spec,
                               const std::vector<InlineAsmCOperand>& operands,
                               std::vector<int>& materializedTemps) {
        switch (templ.kind) {
            case InlineAsmTemplateOperand::Kind::Register:
                return templ.reg;
            case InlineAsmTemplateOperand::Kind::Placeholder: {
                if (templ.index < 0 || static_cast<size_t>(templ.index) >= operands.size()) {
                    throw CompileError("exec_instr operand placeholder out of range: " + templ.original);
                }
                const InlineAsmCOperand& op = operands[static_cast<size_t>(templ.index)];
                if (!op.immediate) return op.reg;
                int r = allocTemp();
                out_.emitMovI(r, op.immediateValue);
                materializedTemps.push_back(r);
                return r;
            }
            case InlineAsmTemplateOperand::Kind::Immediate: {
                int r = allocTemp();
                out_.emitMovI(r, templ.immediate);
                materializedTemps.push_back(r);
                return r;
            }
            case InlineAsmTemplateOperand::Kind::Label: {
                int r = allocTemp();
                emitInlineAsmMovIPatch(r, inlineAsmPatchLabel(spec, templ.label));
                materializedTemps.push_back(r);
                return r;
            }
        }
        throw CompileError("internal exec_instr register decode failed");
    }

    void emitInlineAsmInstructionLine(const std::string& line, const std::vector<InlineAsmCOperand>& operands) {
        std::vector<std::string> toks = tokenizeInlineAsmLine(line);
        if (toks.empty()) return;
        std::string mnemonic = asciiUpper(toks[0]);
        auto& specs = inlineAsmInstrSpecs();
        auto it = specs.find(mnemonic);
        if (it == specs.end()) throw CompileError("exec_instr unknown VM instruction: " + toks[0]);
        const InlineAsmInstrSpec& spec = it->second;

        if (toks.size() - 1 != spec.fields.size()) {
            std::ostringstream ss;
            ss << "exec_instr " << toks[0] << " expects " << spec.fields.size()
               << " operands, got " << (toks.size() - 1);
            throw CompileError(ss.str());
        }

        std::vector<InlineAsmTemplateOperand> templ;
        for (size_t i = 1; i < toks.size(); ++i) templ.push_back(parseInlineAsmTemplateOperand(toks[i]));
        if (spec.op == OP_JMPI) hasInlineOptimizationBarrier_ = true;
        for (const InlineAsmTemplateOperand& operand : templ) {
            if (operand.kind == InlineAsmTemplateOperand::Kind::Label &&
                spec.op != OP_CALL && spec.op != OP_JMP &&
                spec.op != OP_JMPZ && spec.op != OP_JMPNZ) {
                hasInlineOptimizationBarrier_ = true;
            }
        }

        struct EncodedField {
            InlineAsmFieldKind kind = InlineAsmFieldKind::Reg;
            uint8_t reg = 0;
            uint32_t immediate = 0;
            std::string label;
        };

        std::vector<int> materializedTemps;
        std::vector<EncodedField> encoded;
        for (size_t i = 0; i < spec.fields.size(); ++i) {
            InlineAsmFieldKind kind = spec.fields[i];
            EncodedField field;
            field.kind = kind;
            if (kind == InlineAsmFieldKind::Reg) {
                int r = inlineAsmRegisterValue(templ[i], spec, operands, materializedTemps);
                if (r < 0 || r > REG_FP) throw CompileError("exec_instr register operand out of VM range");
                field.reg = static_cast<uint8_t>(r);
            } else if (kind == InlineAsmFieldKind::Imm16) {
                if (templ[i].kind == InlineAsmTemplateOperand::Kind::Label) {
                    throw CompileError("exec_instr labels are not valid 16-bit immediates");
                }
                uint32_t value = inlineAsmImmediateValue(templ[i], spec, operands);
                if (value > 0xFFFFu) throw CompileError("exec_instr 16-bit immediate out of range");
                field.immediate = value;
            } else {
                if (templ[i].kind == InlineAsmTemplateOperand::Kind::Label) {
                    field.label = inlineAsmPatchLabel(spec, templ[i].label);
                } else {
                    field.immediate = inlineAsmImmediateValue(templ[i], spec, operands);
                }
            }
            encoded.push_back(std::move(field));
        }

        out_.emitU8(static_cast<uint8_t>(spec.op));
        for (const EncodedField& field : encoded) {
            if (field.kind == InlineAsmFieldKind::Reg) {
                out_.emitU8(field.reg);
            } else if (field.kind == InlineAsmFieldKind::Imm16) {
                out_.emitU16(static_cast<uint16_t>(field.immediate));
            } else if (!field.label.empty()) {
                out_.emitAddrPatch(field.label);
            } else {
                out_.emitU32(field.immediate);
            }
        }
        if (spec.appendTerrainScratchRegs) {
            for (int r = 1; r <= 25; ++r) out_.emitU8(static_cast<uint8_t>(r));
        }
        for (int r : materializedTemps) freeTemp(r);
    }

    void emitInlineAsmTemplate(const std::string& asmText, const std::vector<InlineAsmCOperand>& operands) {
        std::vector<std::string> lines = splitInlineAsmStatements(asmText);
        if (lines.empty()) throw CompileError("exec_instr requires at least one VM instruction");
        for (const std::string& line : lines) emitInlineAsmInstructionLine(line, operands);
    }

    void parseExecInstrStatement() {
        expectIdent(); // exec_instr
        match("volatile");
        expect("(");
        std::string asmText = expectStringLiteral("exec_instr instruction string");

        std::vector<InlineAsmCOperand> operands;
        if (match(":")) {
            parseInlineAsmCOperandList(operands, true);
            if (match(":")) {
                parseInlineAsmCOperandList(operands, false);
                if (match(":")) parseInlineAsmClobbers();
            }
        }
        expect(")");

        emitInlineAsmTemplate(asmText, operands);

        for (InlineAsmCOperand& op : operands) {
            if (!op.output) continue;
            Expr value{op.reg, op.type};
            Expr stored = emitStoreLValue(op.lvalue, value);
            freeLValue(op.lvalue);
            freeExpr(stored);
            op.reg = -1;
            op.hasLValue = false;
        }
        for (InlineAsmCOperand& op : operands) {
            if (!op.output && !op.immediate) {
                freeTemp(op.reg);
                op.reg = -1;
            }
        }
    }

    // ----- built-ins -----
    bool isVoidBuiltin(const std::string& name) const {
        static const std::set<std::string> builtins = {
            "halt", "drawBuffer", "present", "clearBuffer", "clear",
            "putPixel", "fillRect2D", "fillRect2DTex", "fillRect2DTexMasking",
            "putFont", "putGlyph",
            "presentVga4", "clearVga4", "putPixelVga4", "fillRectVga4",
            "drawLineVga4", "putFontVga4", "putGlyphVga4",
            "drawLine", "fillTri", "fillTriGouraud", "fillTri3DZ", "fillQuad3DZ",
            "fillTri3DGouraudZ", "fillTri3DShadedZ",
            "fillQuad3DGouraudZ", "fillQuad3DShadedZ",
            "fillTri3DTexZ", "fillQuad3DTexZ", "fillQuad3DTexZTiled",
            "fillTri3DTexZMask", "fillTri3DTexZMasked",
            "fillQuad3DTexZMask", "fillQuad3DTexZMasked",
            "fillPackedTerrainMeshList",
            "renderStats", "key", "gpioMode", "pinMode", "gpioSet", "digitalWrite",
            "runProg", "runProgram"
        };
        return builtins.count(name) != 0;
    }

    Expr requireUInt(Expr e, const char* what) {
        e = ensureRValue(e);
        if (!isNumeric(e.type)) error(cur(), std::string(what) + " must be numeric");
        return ensureRValue(convertExpr(e, makeType(TypeKind::UInt)));
    }

    Expr requireFloat(Expr e, const char* what) {
        e = ensureRValue(e);
        if (!isNumeric(e.type)) error(cur(), std::string(what) + " must be numeric");
        return ensureRValue(convertExpr(e, makeType(TypeKind::Float)));
    }

    Expr requireUIntOrPointer(Expr e, const char* what) {
        e = ensureRValue(e);
        if (!isNumeric(e.type) && !isPointer(e.type)) error(cur(), std::string(what) + " must be numeric or pointer");
        if (isPointer(e.type)) {
            out_.emitMovI(REG_SCRATCH, 2u);
            out_.emitBin(OP_USHR, e.reg, REG_SCRATCH, e.reg);
            e.type = makeType(TypeKind::UInt);
            return e;
        }
        return ensureRValue(convertExpr(e, makeType(TypeKind::UInt)));
    }

    Expr makeUIntConst(uint32_t value) {
        int r = allocTemp();
        out_.emitMovI(r, value);
        return Expr{r, makeType(TypeKind::UInt)};
    }

    bool isByteElementType(const CType& t) const {
        return isInteger(t) && t.bits == 8;
    }

    void emitWordAddressToByteAddress(int reg) {
        out_.emitMovI(REG_SCRATCH, 2u);
        out_.emitBin(OP_SHL, reg, REG_SCRATCH, reg);
    }

    Expr requireSdWordBuffer(Expr e, const char* what) {
        if (e.isLValue && e.lvalue.isArray) {
            if (isAggregate(e.lvalue.type)) error(cur(), std::string(what) + " cannot be an aggregate array");
            Expr out;
            out.reg = e.lvalue.addrReg;
            out.type = makeType(TypeKind::UInt);
            return out;
        }

        e = ensureRValue(e);
        if (isPointer(e.type)) {
            if (!e.type.pointee || isVoidType(*e.type.pointee)) {
                error(cur(), std::string(what) + " cannot be a void pointer");
            }
            out_.emitMovI(REG_SCRATCH, 2u);
            out_.emitBin(OP_USHR, e.reg, REG_SCRATCH, e.reg);
            e.type = makeType(TypeKind::UInt);
            return e;
        }
        if (isInteger(e.type)) return convertExpr(e, makeType(TypeKind::UInt));
        error(cur(), std::string(what) + " must be an array, pointer, or VM word address");
    }

    Expr requireFileByteAddress(Expr e, const char* what) {
        if (e.isLValue && e.lvalue.isArray) {
            if (!isByteElementType(e.lvalue.type)) {
                error(cur(), std::string(what) + " must be an 8-bit array, 8-bit pointer, or raw VM byte address");
            }
            Expr out;
            out.reg = e.lvalue.addrReg;
            out.type = makeType(TypeKind::UInt);
            emitWordAddressToByteAddress(out.reg);
            return out;
        }

        e = ensureRValue(e);
        if (isPointer(e.type)) {
            if (!e.type.pointee || !isByteElementType(*e.type.pointee)) {
                error(cur(), std::string(what) + " pointer must point to an 8-bit type");
            }
            e.type = makeType(TypeKind::UInt);
            return e;
        }
        if (isInteger(e.type)) return convertExpr(e, makeType(TypeKind::UInt));
        error(cur(), std::string(what) + " must be an 8-bit array, 8-bit pointer, or raw VM byte address");
    }

    SdArrayBuffer requireSdCharArray(Expr e, const char* what) {
        if (!e.isLValue || !e.lvalue.isArray || !e.lvalue.type.isChar) {
            error(cur(), std::string(what) + " must be a char array with known length");
        }
        SdArrayBuffer out;
        out.base.reg = e.lvalue.addrReg;
        out.base.type = makeType(TypeKind::UInt);
        out.length = e.lvalue.length;
        return out;
    }

    void parseVoidBuiltinStatement() {
        std::string name = expectIdent();
        expect("(");

        if (name == "halt") {
            expect(")");
            out_.emitHalt();
            return;
        }
        if (name == "drawBuffer" || name == "present") {
            expect(")");
            out_.emitDrawBuff();
            return;
        }
        if (name == "clearBuffer" || name == "clear") {
            Expr color = requireUInt(parseExpressionNoComma(), "clear color");
            expect(")");
            out_.emitClearBuff(color.reg);
            freeExpr(color);
            return;
        }
        if (name == "presentVga4") {
            expect(")");
            out_.emitVga4Present();
            return;
        }
        if (name == "clearVga4") {
            Expr color = requireUInt(parseExpressionNoComma(), "VGA4 palette index");
            expect(")");
            out_.emitVga4Clear(color.reg);
            freeExpr(color);
            return;
        }
        if (name == "putPixelVga4") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(3);
            for (auto& e : a) e = requireUInt(e, "putPixelVga4 argument");
            out_.emitVga4PutPixel(a[0].reg, a[1].reg, a[2].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillRectVga4") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(5);
            for (auto& e : a) e = requireUInt(e, "fillRectVga4 argument");
            out_.emitVga4FillRect(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "drawLineVga4") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(5);
            for (auto& e : a) e = requireUInt(e, "drawLineVga4 argument");
            out_.emitVga4DrawLine(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "putFontVga4" || name == "putGlyphVga4") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(6);
            for (int i = 0; i < 4; ++i) a[i] = requireUInt(a[i], "putGlyphVga4 coordinate or size argument");
            a[4] = requireUIntOrPointer(a[4], "putGlyphVga4 glyph base argument");
            a[5] = requireUInt(a[5], "putGlyphVga4 palette index argument");
            out_.emitVga4PutGlyph(a[0].reg, a[1].reg, a[3].reg, a[2].reg, a[4].reg, a[5].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "renderStats") {
            Expr enabled = requireUInt(parseExpressionNoComma(), "renderStats enabled flag");
            expect(")");
            out_.emitSetRenderStats(enabled.reg);
            freeExpr(enabled);
            return;
        }
        if (name == "runProg" || name == "runProgram") {
            SdArrayBuffer filename = requireSdCharArray(parseExpressionNoComma(), (name + " filename").c_str());
            expect(",");
            Expr location = requireUInt(parseExpressionNoComma(), (name + " location").c_str());
            expect(")");
            Expr filenameLen = makeUIntConst(filename.length);
            out_.emitRunProg(filename.base.reg, filenameLen.reg, location.reg);
            freeExpr(filenameLen);
            freeExpr(location);
            freeExpr(filename.base);
            return;
        }
        if (name == "putPixel") {
            Expr pix = requireUInt(parseExpressionNoComma(), "pixel index"); expect(",");
            Expr col = requireUInt(parseExpressionNoComma(), "pixel color"); expect(")");
            out_.emitPutPixel(pix.reg, col.reg);
            freeExpr(col); freeExpr(pix);
            return;
        }
        if (name == "fillRect2D") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(5);
            for (auto& e : a) e = requireUInt(e, "fillRect2D argument");
            out_.emitFillRect2D(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillRect2DTex") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(5);
            for (int i = 0; i < 4; ++i) a[i] = requireUInt(a[i], "fillRect2DTex coordinate or size argument");
            a[4] = requireUIntOrPointer(a[4], "fillRect2DTex texture base argument");
            out_.emitFillRect2DTex(a[0].reg, a[1].reg, a[3].reg, a[2].reg, a[4].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillRect2DTexMasking") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(6);
            for (int i = 0; i < 4; ++i) a[i] = requireUInt(a[i], "fillRect2DTexMasking coordinate or size argument");
            a[4] = requireUIntOrPointer(a[4], "fillRect2DTexMasking texture base argument");
            a[5] = requireUIntOrPointer(a[5], "fillRect2DTexMasking alpha base argument");
            out_.emitFillRect2DTexMasking(a[0].reg, a[1].reg, a[3].reg, a[2].reg, a[4].reg, a[5].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "putFont" || name == "putGlyph") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(6);
            for (int i = 0; i < 4; ++i) a[i] = requireUInt(a[i], "putFont coordinate or size argument");
            a[4] = requireUIntOrPointer(a[4], "putFont glyph base argument");
            a[5] = requireUInt(a[5], "putFont color argument");
            out_.emitPutFont(a[0].reg, a[1].reg, a[3].reg, a[2].reg, a[4].reg, a[5].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "drawLine") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(5);
            for (auto& e : a) e = requireUInt(e, "drawLine argument");
            out_.emitDrawLine(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTri") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(7);
            for (auto& e : a) e = requireUInt(e, "fillTri argument");
            out_.emitFillTri(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg, a[5].reg, a[6].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTriGouraud") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(12);
            for (auto& e : a) e = requireUInt(e, "fillTriGouraud argument");
            out_.emitFillTriGouraud(a[0].reg, a[1].reg, a[2].reg, a[3].reg,
                                    a[4].reg, a[5].reg, a[6].reg, a[7].reg,
                                    a[8].reg, a[9].reg, a[10].reg, a[11].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTri3DZ") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(11);
            for (int i = 0; i < 9; ++i) a[i] = requireFloat(a[i], "fillTri3DZ vertex argument");
            a[9] = requireUInt(a[9], "fillTri3DZ color argument");
            a[10] = requireUIntOrPointer(a[10], "fillTri3DZ transform base argument");
            out_.emitFillTri3DZ(a[0].reg, a[1].reg, a[2].reg,
                                a[3].reg, a[4].reg, a[5].reg,
                                a[6].reg, a[7].reg, a[8].reg,
                                a[9].reg, a[10].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTri3DGouraudZ" || name == "fillTri3DShadedZ") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(13);
            for (int i = 0; i < 12; i += 4) {
                a[i + 0] = requireFloat(a[i + 0], "fillTri3DGouraudZ vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillTri3DGouraudZ vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillTri3DGouraudZ vertex argument");
                a[i + 3] = requireUInt(a[i + 3], "fillTri3DGouraudZ color argument");
            }
            a[12] = requireUIntOrPointer(a[12], "fillTri3DGouraudZ transform base argument");
            out_.emitFillTri3DGouraudZ(a[0].reg, a[1].reg, a[2].reg, a[3].reg,
                                       a[4].reg, a[5].reg, a[6].reg, a[7].reg,
                                       a[8].reg, a[9].reg, a[10].reg, a[11].reg,
                                       a[12].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTri3DTexZ") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(20);
            for (int i = 0; i < 15; i += 5) {
                a[i + 0] = requireFloat(a[i + 0], "fillTri3DTexZ vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillTri3DTexZ vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillTri3DTexZ vertex argument");
                a[i + 3] = requireFloat(a[i + 3], "fillTri3DTexZ u argument");
                a[i + 4] = requireFloat(a[i + 4], "fillTri3DTexZ v argument");
            }
            a[15] = requireUIntOrPointer(a[15], "fillTri3DTexZ texture base argument");
            a[16] = requireUInt(a[16], "fillTri3DTexZ texture width argument");
            a[17] = requireUInt(a[17], "fillTri3DTexZ texture height argument");
            a[18] = requireUInt(a[18], "fillTri3DTexZ flags argument");
            a[19] = requireUIntOrPointer(a[19], "fillTri3DTexZ transform base argument");
            out_.emitFillTri3DTexZ(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg,
                                   a[5].reg, a[6].reg, a[7].reg, a[8].reg, a[9].reg,
                                   a[10].reg, a[11].reg, a[12].reg, a[13].reg, a[14].reg,
                                   a[15].reg, a[16].reg, a[17].reg, a[18].reg, a[19].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillTri3DTexZMask" || name == "fillTri3DTexZMasked") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(21);
            for (int i = 0; i < 15; i += 5) {
                a[i + 0] = requireFloat(a[i + 0], "fillTri3DTexZMask vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillTri3DTexZMask vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillTri3DTexZMask vertex argument");
                a[i + 3] = requireFloat(a[i + 3], "fillTri3DTexZMask u argument");
                a[i + 4] = requireFloat(a[i + 4], "fillTri3DTexZMask v argument");
            }
            a[15] = requireUIntOrPointer(a[15], "fillTri3DTexZMask texture base argument");
            a[16] = requireUInt(a[16], "fillTri3DTexZMask texture width argument");
            a[17] = requireUInt(a[17], "fillTri3DTexZMask texture height argument");
            a[18] = requireUInt(a[18], "fillTri3DTexZMask flags argument");
            a[19] = requireUIntOrPointer(a[19], "fillTri3DTexZMask transform base argument");
            a[20] = requireUIntOrPointer(a[20], "fillTri3DTexZMask mask base argument");
            out_.emitFillTri3DTexZMask(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg,
                                       a[5].reg, a[6].reg, a[7].reg, a[8].reg, a[9].reg,
                                       a[10].reg, a[11].reg, a[12].reg, a[13].reg, a[14].reg,
                                       a[15].reg, a[16].reg, a[17].reg, a[18].reg, a[19].reg,
                                       a[20].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillQuad3DZ") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(14);
            for (int i = 0; i < 12; ++i) a[i] = requireFloat(a[i], "fillQuad3DZ vertex argument");
            a[12] = requireUInt(a[12], "fillQuad3DZ color argument");
            a[13] = requireUIntOrPointer(a[13], "fillQuad3DZ transform base argument");
            out_.emitFillQuad3DZ(a[0].reg, a[1].reg, a[2].reg,
                                 a[3].reg, a[4].reg, a[5].reg,
                                 a[6].reg, a[7].reg, a[8].reg,
                                 a[9].reg, a[10].reg, a[11].reg,
                                 a[12].reg, a[13].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillQuad3DGouraudZ" || name == "fillQuad3DShadedZ") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(17);
            for (int i = 0; i < 16; i += 4) {
                a[i + 0] = requireFloat(a[i + 0], "fillQuad3DGouraudZ vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillQuad3DGouraudZ vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillQuad3DGouraudZ vertex argument");
                a[i + 3] = requireUInt(a[i + 3], "fillQuad3DGouraudZ color argument");
            }
            a[16] = requireUIntOrPointer(a[16], "fillQuad3DGouraudZ transform base argument");
            out_.emitFillQuad3DGouraudZ(a[0].reg, a[1].reg, a[2].reg, a[3].reg,
                                        a[4].reg, a[5].reg, a[6].reg, a[7].reg,
                                        a[8].reg, a[9].reg, a[10].reg, a[11].reg,
                                        a[12].reg, a[13].reg, a[14].reg, a[15].reg,
                                        a[16].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillQuad3DTexZ" || name == "fillQuad3DTexZTiled") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(25);
            for (int i = 0; i < 20; i += 5) {
                a[i + 0] = requireFloat(a[i + 0], "fillQuad3DTexZ vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillQuad3DTexZ vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillQuad3DTexZ vertex argument");
                a[i + 3] = requireFloat(a[i + 3], "fillQuad3DTexZ u argument");
                a[i + 4] = requireFloat(a[i + 4], "fillQuad3DTexZ v argument");
            }
            a[20] = requireUIntOrPointer(a[20], "fillQuad3DTexZ texture base argument");
            a[21] = requireUInt(a[21], "fillQuad3DTexZ texture width argument");
            a[22] = requireUInt(a[22], "fillQuad3DTexZ texture height argument");
            a[23] = requireUInt(a[23], "fillQuad3DTexZ flags argument");
            a[24] = requireUIntOrPointer(a[24], "fillQuad3DTexZ transform base argument");
            out_.emitFillQuad3DTexZ(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg,
                                    a[5].reg, a[6].reg, a[7].reg, a[8].reg, a[9].reg,
                                    a[10].reg, a[11].reg, a[12].reg, a[13].reg, a[14].reg,
                                    a[15].reg, a[16].reg, a[17].reg, a[18].reg, a[19].reg,
                                    a[20].reg, a[21].reg, a[22].reg, a[23].reg, a[24].reg,
                                    name == "fillQuad3DTexZTiled" ? OP_FILLQUAD3D_TEX_Z_TILED : OP_FILLQUAD3D_TEX_Z);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillQuad3DTexZMask" || name == "fillQuad3DTexZMasked") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(26);
            for (int i = 0; i < 20; i += 5) {
                a[i + 0] = requireFloat(a[i + 0], "fillQuad3DTexZMask vertex argument");
                a[i + 1] = requireFloat(a[i + 1], "fillQuad3DTexZMask vertex argument");
                a[i + 2] = requireFloat(a[i + 2], "fillQuad3DTexZMask vertex argument");
                a[i + 3] = requireFloat(a[i + 3], "fillQuad3DTexZMask u argument");
                a[i + 4] = requireFloat(a[i + 4], "fillQuad3DTexZMask v argument");
            }
            a[20] = requireUIntOrPointer(a[20], "fillQuad3DTexZMask texture base argument");
            a[21] = requireUInt(a[21], "fillQuad3DTexZMask texture width argument");
            a[22] = requireUInt(a[22], "fillQuad3DTexZMask texture height argument");
            a[23] = requireUInt(a[23], "fillQuad3DTexZMask flags argument");
            a[24] = requireUIntOrPointer(a[24], "fillQuad3DTexZMask transform base argument");
            a[25] = requireUIntOrPointer(a[25], "fillQuad3DTexZMask mask base argument");
            out_.emitFillQuad3DTexZMask(a[0].reg, a[1].reg, a[2].reg, a[3].reg, a[4].reg,
                                        a[5].reg, a[6].reg, a[7].reg, a[8].reg, a[9].reg,
                                        a[10].reg, a[11].reg, a[12].reg, a[13].reg, a[14].reg,
                                        a[15].reg, a[16].reg, a[17].reg, a[18].reg, a[19].reg,
                                        a[20].reg, a[21].reg, a[22].reg, a[23].reg, a[24].reg,
                                        a[25].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "fillPackedTerrainMeshList") {
            std::vector<Expr> a = parseExpressionListInsideAlreadyOpen(10);
            a[0] = requireUInt(a[0], "fillPackedTerrainMeshList head argument");
            a[1] = requireUIntOrPointer(a[1], "fillPackedTerrainMeshList p0 array argument");
            a[2] = requireUIntOrPointer(a[2], "fillPackedTerrainMeshList p1 array argument");
            a[3] = requireUIntOrPointer(a[3], "fillPackedTerrainMeshList next array argument");
            a[4] = requireUInt(a[4], "fillPackedTerrainMeshList mesh limit argument");
            a[5] = requireUIntOrPointer(a[5], "fillPackedTerrainMeshList config argument");
            a[6] = requireUIntOrPointer(a[6], "fillPackedTerrainMeshList top texture table argument");
            a[7] = requireUIntOrPointer(a[7], "fillPackedTerrainMeshList bottom texture table argument");
            a[8] = requireUIntOrPointer(a[8], "fillPackedTerrainMeshList side texture table argument");
            a[9] = requireUIntOrPointer(a[9], "fillPackedTerrainMeshList transform argument");
            out_.emitFillPackedTerrainMeshList(a[0].reg, a[1].reg, a[2].reg, a[3].reg,
                                               a[4].reg, a[5].reg, a[6].reg, a[7].reg,
                                               a[8].reg, a[9].reg);
            for (Expr e : a) freeExpr(e);
            return;
        }
        if (name == "key") {
            Expr sc = requireUInt(parseExpressionNoComma(), "keyboard scancode");
            expect(",");
            std::string keyDataVar = expectIdent();
            expect(",");
            std::string pressedVar = expectIdent();
            expect(")");
            int kd = allocTemp();
            int pr = allocTemp();
            out_.emitKbRx1(sc.reg, kd, pr);
            emitStoreVar(keyDataVar, Expr{kd, makeType(TypeKind::UInt)});
            emitStoreVar(pressedVar, Expr{pr, makeType(TypeKind::UInt)});
            freeTemp(pr);
            freeTemp(kd);
            freeExpr(sc);
            return;
        }
        if (name == "gpioMode" || name == "pinMode") {
            Expr pin = requireUInt(parseExpressionNoComma(), "GPIO pin");
            expect(",");
            Expr mode = requireUInt(parseExpressionNoComma(), "GPIO mode");
            expect(")");
            out_.emitGpioMode(pin.reg, mode.reg);
            freeExpr(mode); freeExpr(pin);
            return;
        }
        if (name == "gpioSet" || name == "digitalWrite") {
            Expr pin = requireUInt(parseExpressionNoComma(), "GPIO pin");
            expect(",");
            Expr value = requireUInt(parseExpressionNoComma(), "GPIO value");
            expect(")");
            out_.emitGpioSet(pin.reg, value.reg);
            freeExpr(value); freeExpr(pin);
            return;
        }

        error(cur(), "unknown builtin: " + name);
    }

    std::vector<Expr> parseExpressionListInsideAlreadyOpen(size_t expected) {
        std::vector<Expr> regs;
        if (expected == 0) { expect(")"); return regs; }
        for (size_t i = 0; i < expected; ++i) {
            regs.push_back(parseExpressionNoComma());
            if (i + 1 < expected) expect(",");
        }
        expect(")");
        return regs;
    }

    // ----- expressions -----
    bool isAssignmentOp(const std::string& op) const {
        return op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" ||
               op == "%=" || op == "&=" || op == "|=" || op == "^=" ||
               op == "<<=" || op == ">>=";
    }

    Expr parseExpressionNoComma() {
        Expr hir;
        if (tryParseHighLevelExpression(hir)) return hir;
        return parseAssignment();
    }

    Expr parseExpression() {
        Expr lhs = parseExpressionNoComma();
        while (match(",")) {
            freeExpr(lhs);
            lhs = parseExpressionNoComma();
        }
        return lhs;
    }

    Expr parseAssignment() {
        Expr lhs = parseConditional();
        std::string op = cur().text;
        if (!isAssignmentOp(op)) return lhs;

        if (!lhs.isLValue) error(cur(), "left side of assignment is not assignable");
        if (lhs.lvalue.type.isConst) error(cur(), "cannot assign to a const-qualified object");
        pos_++;
        Expr rhs = parseNestedPreserving(lhs, [&]() { return parseAssignment(); });
        if (op != "=") {
            Expr current = emitLoadFromLValue(lhs.lvalue);
            rhs = emitCompound(current, op.substr(0, op.size() - 1), rhs);
        }
        Expr stored = emitStoreLValue(lhs.lvalue, rhs);
        freeLValue(lhs.lvalue);
        return stored;
    }

    Expr parseConditional() {
        Expr cond = parseLogicalOr();
        if (!match("?")) return cond;

        cond = emitTruthy(cond);
        cond = ensureRValue(cond);
        std::string falseLabel = newLabel("cond_false");
        std::string trueConvertLabel = newLabel("cond_true_convert");
        std::string endLabel = newLabel("cond_end");
        out_.emitJmpZ(cond.reg, falseLabel);
        freeExpr(cond);

        Expr trueExpr = parseExpression();
        expect(":");
        if (trueExpr.isLValue && trueExpr.lvalue.isArray) error(cur(), "conditional expression cannot produce an array value");
        if (isAggregate(trueExpr.type) || isVoidType(trueExpr.type)) {
            error(cur(), "conditional expression arms must be scalar values");
        }
        bool trueIsNull = isInteger(trueExpr.type) && constIsZero(trueExpr);
        trueExpr = ensureRValue(trueExpr);
        // Keep this value live until both arm types are known. Its conversion
        // is emitted after the false arm, and executed only on the true path.
        SavedExpr savedTrueExpr = saveExprAcrossNestedParse(trueExpr);
        out_.emitJmp(trueConvertLabel);

        out_.markLabel(falseLabel);
        Expr falseExpr = parseAssignment();
        if (falseExpr.isLValue && falseExpr.lvalue.isArray) error(cur(), "conditional expression cannot produce an array value");
        if (isAggregate(falseExpr.type) || isVoidType(falseExpr.type)) {
            error(cur(), "conditional expression arms must be scalar values");
        }
        bool falseIsNull = isInteger(falseExpr.type) && constIsZero(falseExpr);
        CType resultType;
        if (isNumeric(trueExpr.type) && isNumeric(falseExpr.type)) {
            resultType = commonArithmeticType(trueExpr.type, falseExpr.type);
        } else if (isPointer(trueExpr.type) && falseIsNull) {
            resultType = trueExpr.type;
        } else if (isPointer(falseExpr.type) && trueIsNull) {
            resultType = falseExpr.type;
        } else if (isPointer(trueExpr.type) && isPointer(falseExpr.type)) {
            if (sameType(trueExpr.type, falseExpr.type)) resultType = trueExpr.type;
            else if (trueExpr.type.pointee && isVoidType(*trueExpr.type.pointee)) resultType = trueExpr.type;
            else if (falseExpr.type.pointee && isVoidType(*falseExpr.type.pointee)) resultType = falseExpr.type;
            else error(cur(), "conditional expression has incompatible pointer types");
        } else {
            error(cur(), "conditional expression has incompatible arm types");
        }
        int resultReg = allocTemp();
        int resultHi = isWideScalar(resultType) ? allocTemp() : -1;
        falseExpr = convertExpr(falseExpr, resultType);
        falseExpr = ensureRValue(falseExpr);
        if (isWideScalar(resultType)) {
            if (falseExpr.regHi < 0 || resultHi < 0) error(cur(), "internal error: 64-bit conditional arm is missing high word");
            out_.emitMov(falseExpr.regHi, resultHi);
        }
        out_.emitMov(falseExpr.reg, resultReg);
        freeExpr(falseExpr);
        out_.emitJmp(endLabel);

        out_.markLabel(trueConvertLabel);
        trueExpr = restoreExprAfterNestedParse(std::move(savedTrueExpr));
        trueExpr = ensureRValue(convertExpr(trueExpr, resultType));
        if (isWideScalar(resultType)) out_.emitMov(trueExpr.regHi, resultHi);
        out_.emitMov(trueExpr.reg, resultReg);
        freeExpr(trueExpr);

        out_.markLabel(endLabel);
        return isWideScalar(resultType) ? Expr{resultReg, resultHi, resultType} : Expr{resultReg, resultType};
    }

    Expr parseLogicalOr() {
        Expr lhs = parseLogicalAnd();
        while (match("||")) {
            lhs = emitShortCircuit(lhs, true, [&]() { return parseLogicalAnd(); });
        }
        return lhs;
    }

    Expr parseLogicalAnd() {
        Expr lhs = parseBitwiseOr();
        while (match("&&")) {
            lhs = emitShortCircuit(lhs, false, [&]() { return parseBitwiseOr(); });
        }
        return lhs;
    }

    template<class EmitRhs>
    Expr emitShortCircuit(Expr lhs, bool isOr, EmitRhs emitRhs) {
        lhs = ensureRValue(emitTruthy(lhs));
        std::string endLabel = newLabel("logical_end");
        int branchReg = lhs.reg;
        SavedExpr savedLhs = saveExprAcrossNestedParse(lhs);
        bool spilled = savedExprUsesFrame(savedLhs);
        if (isOr) out_.emitJmpNZ(branchReg, endLabel);
        else out_.emitJmpZ(branchReg, endLabel);
        Expr rhs = ensureRValue(emitTruthy(emitRhs()));
        if (spilled) {
            if (savedLhs.lowSlot == std::numeric_limits<uint32_t>::max()) {
                error(cur(), "internal error: logical expression spill is missing a value slot");
            }
            emitStoreFrameSpill(savedLhs.lowSlot, rhs.reg);
            freeExpr(rhs);
        } else {
            out_.emitMov(rhs.reg, lhs.reg);
            freeExpr(rhs);
        }
        out_.markLabel(endLabel);
        if (spilled) lhs = restoreExprAfterNestedParse(std::move(savedLhs));
        lhs.type = makeType(TypeKind::Int);
        lhs.isConst = false;
        return lhs;
    }

    Expr parseBitwiseOr() {
        Expr lhs = parseBitwiseXor();
        while (match("|")) {
            Expr rhs = parseNestedPreserving(lhs, [&]() { return parseBitwiseXor(); });
            lhs = emitBitwise(lhs, rhs, "|");
        }
        return lhs;
    }

    Expr parseBitwiseXor() {
        Expr lhs = parseBitwiseAnd();
        while (match("^")) {
            Expr rhs = parseNestedPreserving(lhs, [&]() { return parseBitwiseAnd(); });
            lhs = emitBitwise(lhs, rhs, "^");
        }
        return lhs;
    }

    Expr parseBitwiseAnd() {
        Expr lhs = parseEquality();
        while (match("&")) {
            Expr rhs = parseNestedPreserving(lhs, [&]() { return parseEquality(); });
            lhs = emitBitwise(lhs, rhs, "&");
        }
        return lhs;
    }

    Expr parseEquality() {
        Expr lhs = parseRelational();
        for (;;) {
            if (match("==")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseRelational(); }); emitCompareToBool(CMP_EQ, lhs, rhs);
            } else if (match("!=")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseRelational(); }); emitCompareToBool(CMP_NE, lhs, rhs);
            } else break;
        }
        return lhs;
    }

    Expr parseRelational() {
        Expr lhs = parseShift();
        for (;;) {
            if (match("<")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseShift(); }); emitCompareToBool(CMP_LT, lhs, rhs);
            } else if (match(">")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseShift(); }); emitCompareToBool(CMP_GT, lhs, rhs);
            } else if (match("<=")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseShift(); }); emitCompareToBool(CMP_LE, lhs, rhs);
            } else if (match(">=")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseShift(); }); emitCompareToBool(CMP_GE, lhs, rhs);
            } else break;
        }
        return lhs;
    }

    Expr parseShift() {
        Expr lhs = parseAdditive();
        for (;;) {
            if (match("<<")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseAdditive(); }); lhs = emitShift(lhs, rhs, true);
            } else if (match(">>")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseAdditive(); }); lhs = emitShift(lhs, rhs, false);
            } else break;
        }
        return lhs;
    }

    Expr parseAdditive() {
        Expr lhs = parseMultiplicative();
        for (;;) {
            if (match("+")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseMultiplicative(); }); lhs = emitBinaryArithmetic(lhs, rhs, OP_ADD, OP_ADDF, OP_ADD, true);
            } else if (match("-")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseMultiplicative(); }); lhs = emitBinaryArithmetic(lhs, rhs, OP_SUB, OP_SUBF, OP_SUB, true);
            } else break;
        }
        return lhs;
    }

    Expr parseMultiplicative() {
        Expr lhs = parseUnary();
        for (;;) {
            if (match("*")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseUnary(); }); lhs = emitBinaryArithmetic(lhs, rhs, OP_MUL, OP_MULF, OP_MUL, true);
            } else if (match("/")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseUnary(); }); lhs = emitDiv(lhs, rhs);
            } else if (match("%")) {
                Expr rhs = parseNestedPreserving(lhs, [&]() { return parseUnary(); }); lhs = emitMod(lhs, rhs);
            } else break;
        }
        return lhs;
    }

    Expr emitBinaryArithmetic(Expr lhs, Expr rhs, Opcode intOp, Opcode floatOp, Opcode uintOp, bool allowFloat) {
        if (lhs.isLValue && lhs.lvalue.isArray) lhs = ensureRValue(lhs);
        if (rhs.isLValue && rhs.lvalue.isArray) rhs = ensureRValue(rhs);
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            CType t = commonArithmeticType(lhs.type, rhs.type);
            if ((t.kind == TypeKind::Float || t.kind == TypeKind::Double) && !allowFloat) error(cur(), "operator does not support float operands");
            lhs = convertExpr(lhs, t);
            rhs = convertExpr(rhs, t);
            if (t.kind == TypeKind::Double) {
                double a = bitsToDouble(constAsU64(lhs));
                double b = bitsToDouble(constAsU64(rhs));
                double result = 0.0;
                if (intOp == OP_ADD) result = a + b;
                else if (intOp == OP_SUB) result = a - b;
                else if (intOp == OP_MUL) result = a * b;
                else error(cur(), "internal error: unsupported folded double operator");
                return makeConstExpr64(doubleBits(result), t);
            }
            if (t.kind == TypeKind::Float) {
                float a = bitsToFloat(lhs.constValue);
                float b = bitsToFloat(rhs.constValue);
                float result = 0.0f;
                if (floatOp == OP_ADDF) result = a + b;
                else if (floatOp == OP_SUBF) result = a - b;
                else if (floatOp == OP_MULF) result = a * b;
                else error(cur(), "internal error: unsupported folded float operator");
                return makeConstExpr(floatBits(result), t);
            }
            if (isWideInteger(t)) {
                uint64_t a = constAsU64(lhs);
                uint64_t b = constAsU64(rhs);
                uint64_t result = 0;
                if (intOp == OP_ADD) result = a + b;
                else if (intOp == OP_SUB) result = a - b;
                else if (intOp == OP_MUL) result = a * b;
                else error(cur(), "internal error: unsupported folded 64-bit integer operator");
                return makeConstExpr64(truncateConst64ToType(result, t), t);
            }
            uint32_t result = 0;
            if (intOp == OP_ADD) result = lhs.constValue + rhs.constValue;
            else if (intOp == OP_SUB) result = lhs.constValue - rhs.constValue;
            else if (intOp == OP_MUL) result = lhs.constValue * rhs.constValue;
            else error(cur(), "internal error: unsupported folded integer operator");
            return makeConstExpr(truncateConstToType(result, t), t);
        }

        if (isPointer(lhs.type) || isPointer(rhs.type)) {
            lhs = ensureRValue(lhs);
            rhs = ensureRValue(rhs);
            bool isAdd = intOp == OP_ADD;
            bool isSub = intOp == OP_SUB;
            if (!isAdd && !isSub) error(cur(), "only + and - are supported for pointers");
            return emitPointerArithmetic(lhs, rhs, isAdd);
        }
        CType t = commonArithmeticType(lhs.type, rhs.type);
        if ((t.kind == TypeKind::Float || t.kind == TypeKind::Double) && !allowFloat) error(cur(), "operator does not support float operands");
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, t);
        if (isPlainConst(rhs) && (intOp == OP_ADD || intOp == OP_SUB) && constIsZero(rhs)) return lhs;
        if (isPlainConst(rhs) && intOp == OP_MUL && constIsOne(rhs)) return lhs;
        if (isPlainConst(lhs) && intOp == OP_ADD && constIsZero(lhs)) return rhs;
        if (isPlainConst(lhs) && intOp == OP_MUL && constIsOne(lhs)) return rhs;
        lhs = ensureRValue(lhs);
        rhs = ensureRValue(rhs);
        if (t.kind == TypeKind::Double) {
            const char* helper = nullptr;
            if (intOp == OP_ADD) helper = "__vmcc_d_add";
            else if (intOp == OP_SUB) helper = "__vmcc_d_sub";
            else if (intOp == OP_MUL) helper = "__vmcc_d_mul";
            else error(cur(), "runtime double arithmetic operator is not implemented yet");
            return emitInternalRawCall(helper, {lhs, rhs}, t);
        }
        if (isWideInteger(t)) {
            if (lhs.regHi < 0 || rhs.regHi < 0) error(cur(), "internal error: 64-bit arithmetic is missing high word");
            if (intOp == OP_MUL) {
                return emitWideMultiply(lhs, rhs, t);
            } else if (intOp == OP_ADD) {
                emitWideAddRegs(lhs.reg, lhs.regHi, rhs.reg, rhs.regHi);
            } else if (intOp == OP_SUB) {
                emitWideSubRegs(lhs.reg, lhs.regHi, rhs.reg, rhs.regHi);
            } else {
                error(cur(), "runtime 64-bit arithmetic operator is not implemented yet");
            }
            lhs.type = t;
            freeExpr(rhs);
            return lhs;
        }
        out_.emitBin(t.kind == TypeKind::Float ? floatOp : (t.kind == TypeKind::UInt ? uintOp : intOp), lhs.reg, rhs.reg, lhs.reg);
        lhs.type = t;
        freeExpr(rhs);
        return lhs;
    }

    void scaleIntegerForPointer(Expr& idx, const CType& elemType) {
        if (!isInteger(idx.type)) error(cur(), "pointer arithmetic requires an integer offset");
        if (isWideInteger(idx.type)) idx = convertExpr(idx, makeType(TypeKind::UInt));
        if (isVoidType(elemType)) error(cur(), "cannot do arithmetic on void pointer");
        uint32_t scale = typeSizeBytes(elemType);
        if (scale != 1) {
            int s = allocTemp();
            out_.emitMovI(s, scale);
            out_.emitBin(OP_MUL, idx.reg, s, idx.reg);
            freeTemp(s);
        }
    }

    Expr emitPointerArithmetic(Expr lhs, Expr rhs, bool add) {
        if (isPointer(lhs.type) && isInteger(rhs.type)) {
            scaleIntegerForPointer(rhs, *lhs.type.pointee);
            out_.emitBin(add ? OP_ADD : OP_SUB, lhs.reg, rhs.reg, lhs.reg);
            freeExpr(rhs);
            return lhs;
        }
        if (isInteger(lhs.type) && isPointer(rhs.type) && add) {
            scaleIntegerForPointer(lhs, *rhs.type.pointee);
            out_.emitBin(OP_ADD, rhs.reg, lhs.reg, lhs.reg);
            lhs.type = rhs.type;
            freeExpr(rhs);
            return lhs;
        }
        if (isPointer(lhs.type) && isPointer(rhs.type) && !add) {
            out_.emitBin(OP_SUB, lhs.reg, rhs.reg, lhs.reg);
            if (!lhs.type.pointee || isVoidType(*lhs.type.pointee)) error(cur(), "cannot subtract void pointers");
            uint32_t scale = typeSizeBytes(*lhs.type.pointee);
            if (scale != 1) {
                int s = allocTemp();
                out_.emitMovI(s, scale);
                out_.emitBin(OP_SDIV, lhs.reg, s, lhs.reg);
                freeTemp(s);
            }
            lhs.type = makeType(TypeKind::Int);
            freeExpr(rhs);
            return lhs;
        }
        error(cur(), "invalid pointer arithmetic operands");
    }

    Expr emitDiv(Expr lhs, Expr rhs) {
        CType t = commonArithmeticType(lhs.type, rhs.type);
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, t);
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            if (t.kind == TypeKind::Double) {
                return makeConstExpr64(doubleBits(bitsToDouble(constAsU64(lhs)) / bitsToDouble(constAsU64(rhs))), t);
            }
            if (t.kind == TypeKind::Float) {
                return makeConstExpr(floatBits(bitsToFloat(lhs.constValue) / bitsToFloat(rhs.constValue)), t);
            }
            if (isWideInteger(t)) {
                uint64_t a = constAsU64(lhs);
                uint64_t b = constAsU64(rhs);
                if (t.kind == TypeKind::UInt) return makeConstExpr64(b == 0ull ? 0ull : a / b, t);
                return makeConstExpr64(truncDivS64Const(a, b), t);
            }
            if (t.kind == TypeKind::UInt) {
                uint32_t b = rhs.constValue;
                return makeConstExpr(b == 0u ? 0u : lhs.constValue / b, t);
            }
            return makeConstExpr(truncDivS32Const(lhs.constValue, rhs.constValue), t);
        }
        if (isPlainConst(rhs) && constIsOne(rhs)) return lhs;
        lhs = ensureRValue(lhs);
        rhs = ensureRValue(rhs);
        if (t.kind == TypeKind::Double) return emitInternalRawCall("__vmcc_d_div", {lhs, rhs}, t);
        if (isWideInteger(t)) return emitWideDivModRuntime(lhs, rhs, t, false);
        Opcode op = (t.kind == TypeKind::Float) ? OP_DIVF : (t.kind == TypeKind::UInt ? OP_UDIV : OP_SDIV);
        out_.emitBin(op, lhs.reg, rhs.reg, lhs.reg);
        lhs.type = t;
        freeExpr(rhs);
        return lhs;
    }

    Expr emitMod(Expr lhs, Expr rhs) {
        CType t = commonArithmeticType(lhs.type, rhs.type);
        if (t.kind == TypeKind::Float || t.kind == TypeKind::Double) error(cur(), "modulo operator does not support float operands");
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, t);
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            if (isWideInteger(t)) {
                uint64_t a = constAsU64(lhs);
                uint64_t b = constAsU64(rhs);
                if (t.kind == TypeKind::UInt) return makeConstExpr64(b == 0ull ? 0ull : a % b, t);
                return makeConstExpr64(truncModS64Const(a, b), t);
            }
            if (t.kind == TypeKind::UInt) {
                uint32_t b = rhs.constValue;
                return makeConstExpr(b == 0u ? 0u : lhs.constValue % b, t);
            }
            return makeConstExpr(truncModS32Const(lhs.constValue, rhs.constValue), t);
        }
        lhs = ensureRValue(lhs);
        rhs = ensureRValue(rhs);
        if (isWideInteger(t)) return emitWideDivModRuntime(lhs, rhs, t, true);
        out_.emitBin(t.kind == TypeKind::UInt ? OP_UMOD : OP_SMOD, lhs.reg, rhs.reg, lhs.reg);
        lhs.type = t;
        freeExpr(rhs);
        return lhs;
    }

    Expr emitBitwise(Expr lhs, Expr rhs, const std::string& op) {
        if (!isInteger(lhs.type) || !isInteger(rhs.type)) error(cur(), "bitwise operators require int or uint operands");
        CType t = commonArithmeticType(lhs.type, rhs.type);
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, t);
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            if (isWideInteger(t)) {
                uint64_t a = constAsU64(lhs);
                uint64_t b = constAsU64(rhs);
                uint64_t result = 0;
                if (op == "|") result = a | b;
                else if (op == "^") result = a ^ b;
                else if (op == "&") result = a & b;
                else error(cur(), "internal error: invalid bitwise operator");
                return makeConstExpr64(truncateConst64ToType(result, t), t);
            }
            uint32_t result = 0;
            if (op == "|") result = lhs.constValue | rhs.constValue;
            else if (op == "^") result = lhs.constValue ^ rhs.constValue;
            else if (op == "&") result = lhs.constValue & rhs.constValue;
            else error(cur(), "internal error: invalid bitwise operator");
            return makeConstExpr(truncateConstToType(result, t), t);
        }
        if (op == "|" && isPlainConst(rhs) && constIsZero(rhs)) return lhs;
        if (op == "|" && isPlainConst(lhs) && constIsZero(lhs)) return rhs;
        if (op == "^" && isPlainConst(rhs) && constIsZero(rhs)) return lhs;
        if (op == "^" && isPlainConst(lhs) && constIsZero(lhs)) return rhs;
        lhs = ensureRValue(lhs);
        rhs = ensureRValue(rhs);
        Opcode opcode = OP_AND;
        if (op == "|") opcode = OP_OR;
        else if (op == "^") opcode = OP_XOR;
        else if (op == "&") opcode = OP_AND;
        else error(cur(), "internal error: invalid bitwise operator");
        if (isWideInteger(t)) {
            if (lhs.regHi < 0 || rhs.regHi < 0) error(cur(), "internal error: 64-bit bitwise operation is missing high word");
            out_.emitBin(opcode, lhs.reg, rhs.reg, lhs.reg);
            out_.emitBin(opcode, lhs.regHi, rhs.regHi, lhs.regHi);
            lhs.type = t;
            freeExpr(rhs);
            return lhs;
        }
        out_.emitBin(opcode, lhs.reg, rhs.reg, lhs.reg);
        lhs.type = t;
        freeExpr(rhs);
        return lhs;
    }

    Expr emitShift(Expr lhs, Expr rhs, bool left) {
        if (!isInteger(lhs.type) || !isInteger(rhs.type)) error(cur(), "shift operators require int or uint operands");
        CType t = promotedIntegerType(lhs.type);
        lhs = convertExpr(lhs, t);
        rhs = convertExpr(rhs, makeType(TypeKind::UInt));
        if (isPlainConst(lhs) && isPlainConst(rhs)) {
            if (isWideInteger(lhs.type)) {
                uint32_t amount = rhs.constValue & 63u;
                uint64_t result = 0;
                if (left) result = constAsU64(lhs) << amount;
                else if (lhs.type.kind == TypeKind::UInt) result = constAsU64(lhs) >> amount;
                else result = static_cast<uint64_t>(constAsI64(lhs) >> amount);
                return makeConstExpr64(truncateConst64ToType(result, lhs.type), lhs.type);
            } else {
                uint32_t amount = rhs.constValue & 31u;
                uint32_t result = 0;
                if (left) result = lhs.constValue << amount;
                else if (lhs.type.kind == TypeKind::UInt) result = lhs.constValue >> amount;
                else result = static_cast<uint32_t>(static_cast<int32_t>(lhs.constValue) >> amount);
                return makeConstExpr(truncateConstToType(result, lhs.type), lhs.type);
            }
        }
        if (isPlainConst(rhs) && constIsZero(rhs)) return lhs;
        lhs = ensureRValue(lhs);
        if (isWideInteger(lhs.type)) {
            if (lhs.regHi < 0) error(cur(), "internal error: 64-bit shift is missing high word");
            if (!isPlainConst(rhs)) return emitWideShiftRuntime(lhs, rhs, left);
            uint32_t amount = rhs.constValue & 63u;
            if (amount == 0) return lhs;
            if (left) {
                if (amount < 32u) {
                    int carry = allocTemp();
                    out_.emitMovI(REG_SCRATCH, 32u - amount);
                    out_.emitBin(OP_USHR, lhs.reg, REG_SCRATCH, carry);
                    out_.emitMovI(REG_SCRATCH, amount);
                    out_.emitBin(OP_SHL, lhs.reg, REG_SCRATCH, lhs.reg);
                    out_.emitBin(OP_SHL, lhs.regHi, REG_SCRATCH, lhs.regHi);
                    out_.emitBin(OP_OR, lhs.regHi, carry, lhs.regHi);
                    freeTemp(carry);
                } else {
                    out_.emitMovI(REG_SCRATCH, amount - 32u);
                    out_.emitBin(OP_SHL, lhs.reg, REG_SCRATCH, lhs.regHi);
                    out_.emitMovI(lhs.reg, 0u);
                }
            } else {
                if (amount < 32u) {
                    int oldHi = allocTemp();
                    int carry = allocTemp();
                    out_.emitMov(lhs.regHi, oldHi);
                    out_.emitMovI(REG_SCRATCH, 32u - amount);
                    out_.emitBin(OP_SHL, oldHi, REG_SCRATCH, carry);
                    out_.emitMovI(REG_SCRATCH, amount);
                    out_.emitBin(OP_USHR, lhs.reg, REG_SCRATCH, lhs.reg);
                    out_.emitBin(lhs.type.kind == TypeKind::UInt ? OP_USHR : OP_SSHR, lhs.regHi, REG_SCRATCH, lhs.regHi);
                    out_.emitBin(OP_OR, lhs.reg, carry, lhs.reg);
                    freeTemp(carry);
                    freeTemp(oldHi);
                } else {
                    out_.emitMovI(REG_SCRATCH, amount - 32u);
                    out_.emitBin(lhs.type.kind == TypeKind::UInt ? OP_USHR : OP_SSHR, lhs.regHi, REG_SCRATCH, lhs.reg);
                    if (lhs.type.kind == TypeKind::UInt) {
                        out_.emitMovI(lhs.regHi, 0u);
                    } else {
                        out_.emitMovI(REG_SCRATCH, 31u);
                        out_.emitBin(OP_SSHR, lhs.reg, REG_SCRATCH, lhs.regHi);
                    }
                }
            }
            return lhs;
        }
        rhs = ensureRValue(rhs);
        Opcode op = left ? OP_SHL : (lhs.type.kind == TypeKind::UInt ? OP_USHR : OP_SSHR);
        out_.emitBin(op, lhs.reg, rhs.reg, lhs.reg);
        freeExpr(rhs);
        return lhs;
    }

    Expr parseUnary() {
        if (match("sizeof")) return parseSizeofValue();
        if (match("+")) {
            Expr r = parseUnary();
            if (!isNumeric(r.type)) error(cur(), "unary + requires numeric operand");
            return convertExpr(r, promotedIntegerType(r.type));
        }
        if (match("-")) {
            Expr r = parseUnary();
            r = convertExpr(r, promotedIntegerType(r.type));
            if (isPlainConst(r)) {
                if (r.type.kind == TypeKind::Double) return makeConstExpr64(doubleBits(-bitsToDouble(constAsU64(r))), r.type);
                if (r.type.kind == TypeKind::Float) return makeConstExpr(floatBits(-bitsToFloat(r.constValue)), r.type);
                if (isWideInteger(r.type)) return makeConstExpr64(truncateConst64ToType(0ull - constAsU64(r), r.type), r.type);
                if (isInteger(r.type)) return makeConstExpr(static_cast<uint32_t>(0u - r.constValue), r.type);
            }
            r = ensureRValue(r);
            if (r.type.kind == TypeKind::Double) {
                if (r.regHi < 0) error(cur(), "internal error: double unary - is missing high word");
                out_.emitMovI(REG_SCRATCH, 0x80000000u);
                out_.emitBin(OP_XOR, r.regHi, REG_SCRATCH, r.regHi);
            } else if (r.type.kind == TypeKind::Float) {
                int z = allocTemp();
                out_.emitMovI(z, floatBits(0.0f));
                out_.emitBin(OP_SUBF, z, r.reg, r.reg);
                freeTemp(z);
            } else if (isWideInteger(r.type)) {
                if (r.regHi < 0) error(cur(), "internal error: 64-bit unary - is missing high word");
                out_.emitUnary(OP_NOT, r.reg, r.reg);
                out_.emitUnary(OP_NOT, r.regHi, r.regHi);
                Expr one = makeConstExpr64(1ull, r.type);
                one = materializeConst(one);
                r = emitBinaryArithmetic(r, one, OP_ADD, OP_ADDF, OP_ADD, true);
            } else if (isInteger(r.type)) {
                int z = allocTemp();
                out_.emitMovI(z, 0u);
                out_.emitBin(OP_SUB, z, r.reg, r.reg);
                freeTemp(z);
            } else error(cur(), "unary - requires numeric operand");
            return r;
        }
        if (match("++")) return emitIncDecLValue(parseUnary(), true, true);
        if (match("--")) return emitIncDecLValue(parseUnary(), false, true);
        if (match("&")) {
            Expr target = parseUnary();
            if (!target.isLValue) {
                if (isFunctionPointerType(target.type)) return target;
                error(cur(), "& requires an lvalue or function designator");
            }
            LValue lv = target.lvalue;
            if (lv.mode == AddressMode::BitField) error(cur(), "cannot take the address of a bit-field");
            target.isLValue = false;
            target.reg = lv.addrReg;
            emitLValueAddressToByteAddress(lv, target.reg);
            target.type = makePointer(lv.isArray ? makeArray(lv.type, lv.length) : lv.type);
            return target;
        }
        if (match("*")) {
            Expr ptr = ensureRValue(parseUnary());
            if (!isPointer(ptr.type) || !ptr.type.pointee) error(cur(), "* requires a pointer operand");
            if (isVoidType(*ptr.type.pointee)) error(cur(), "cannot dereference void pointer");
            Expr e;
            CType pointed = *ptr.type.pointee;
            e.type = isArrayType(pointed) && pointed.pointee ? *pointed.pointee : pointed;
            e.isLValue = true;
            if (isArrayType(pointed)) {
                if (!pointed.pointee) error(cur(), "invalid array pointer type");
                e.lvalue = LValue{ptr.reg, *pointed.pointee, true, pointed.arrayLength, AddressMode::ByteArray};
            } else {
                e.lvalue = lvalueFromBytePointer(ptr.reg, e.type);
            }
            return e;
        }
        if (match("~")) {
            Expr r = parseUnary();
            if (!isInteger(r.type)) error(cur(), "~ requires int or uint operand");
            r = convertExpr(r, promotedIntegerType(r.type));
            if (isPlainConst(r) && isWideInteger(r.type)) return makeConstExpr64(truncateConst64ToType(~constAsU64(r), r.type), r.type);
            if (isPlainConst(r)) return makeConstExpr(truncateConstToType(~r.constValue, r.type), r.type);
            r = ensureRValue(r);
            if (isWideInteger(r.type)) {
                if (r.regHi < 0) error(cur(), "internal error: 64-bit bitwise not is missing high word");
                out_.emitUnary(OP_NOT, r.reg, r.reg);
                out_.emitUnary(OP_NOT, r.regHi, r.regHi);
                return r;
            }
            out_.emitUnary(OP_NOT, r.reg, r.reg);
            return r;
        }
        if (match("!")) {
            Expr r = emitTruthy(parseUnary());
            if (isPlainConst(r)) return makeConstExpr(r.constValue ? 0u : 1u, makeType(TypeKind::Int));
            r = ensureRValue(r);
            out_.emitMovI(REG_SCRATCH, 1u);
            out_.emitBin(OP_XOR, r.reg, REG_SCRATCH, r.reg);
            r.type = makeType(TypeKind::Int);
            return r;
        }
        if (cur().text == "(" && isTypeToken(cur(1)) && isCastAhead()) {
            expect("(");
            CType to = parseType();
            expect(")");
            if (isAggregate(to) && cur().text == "{") {
                uint32_t offset = allocFrameSlots(typeSize(to));
                int address = allocTemp();
                emitAddressForFrameOffset(static_cast<int32_t>(offset), address);
                emitZeroWordsAtAddress(address, typeSize(to));
                LValue target{address, to, false, 1, AddressMode::Word};
                parseRuntimeInitializerToLValue(target);
                Expr result;
                result.type = to;
                result.isLValue = true;
                result.lvalue = target;
                return result;
            }
            Expr r = parseUnary();
            if (isVoidType(to)) {
                freeExpr(r);
                Expr result;
                result.type = to;
                return result;
            }
            return convertExpr(r, to);
        }
        return parsePostfix();
    }

    bool isCastAhead() const {
        if (cur().text != "(" || !isTypeToken(cur(1))) return false;
        size_t p = skipTypeAhead(pos_ + 1);
        return p < toks_.size() && toks_[p].text == ")";
    }

    Expr applyIndex(Expr base, Expr index) {
        index = ensureRValue(index);
        if (!isInteger(index.type)) error(cur(), "array index must be int or uint");
        if (isWideInteger(index.type)) index = convertExpr(index, makeType(TypeKind::UInt));

        CType elemType;
        int baseReg = -1;
        bool directArray = base.isLValue && base.lvalue.isArray;
        if (directArray) {
            elemType = base.lvalue.type;
            baseReg = base.lvalue.addrReg;
            base.isLValue = false;
        } else {
            base = ensureRValue(base);
            if (!isPointer(base.type) || !base.type.pointee) error(cur(), "subscript requires an array or pointer");
            elemType = *base.type.pointee;
            if (isVoidType(elemType)) error(cur(), "cannot subscript void pointer");
            baseReg = base.reg;
        }
        bool packedElem = isPackedElementType(elemType);
        if (directArray) {
            if (base.lvalue.mode == AddressMode::ByteArray || isArrayType(elemType)) {
                if (base.lvalue.mode != AddressMode::ByteArray) {
                    out_.emitMovI(REG_SCRATCH, 2u);
                    out_.emitBin(OP_SHL, baseReg, REG_SCRATCH, baseReg);
                }
                uint32_t elemBytes = typeSizeBytes(elemType);
                if (elemBytes != 1) {
                    int s = allocTemp();
                    out_.emitMovI(s, elemBytes);
                    out_.emitBin(OP_MUL, index.reg, s, index.reg);
                    freeTemp(s);
                }
            } else if (packedElem) {
                out_.emitMovI(REG_SCRATCH, packedElementsPerWord(elemType));
                out_.emitBin(OP_MUL, baseReg, REG_SCRATCH, baseReg);
            } else {
                uint32_t elemSlots = typeSize(elemType);
                if (elemSlots != 1) {
                    int s = allocTemp();
                    out_.emitMovI(s, elemSlots);
                    out_.emitBin(OP_MUL, index.reg, s, index.reg);
                    freeTemp(s);
                }
            }
            out_.emitBin(OP_ADD, baseReg, index.reg, baseReg);
        } else {
            uint32_t elemBytes = typeSizeBytes(elemType);
            if (elemBytes != 1) {
                int s = allocTemp();
                out_.emitMovI(s, elemBytes);
                out_.emitBin(OP_MUL, index.reg, s, index.reg);
                freeTemp(s);
            }
            out_.emitBin(OP_ADD, baseReg, index.reg, baseReg);
        }
        freeExpr(index);

        Expr out;
        out.type = isArrayType(elemType) && elemType.pointee ? *elemType.pointee : elemType;
        out.isLValue = true;
        if (directArray) {
            if (isArrayType(elemType)) {
                if (!elemType.pointee) error(cur(), "invalid nested array type");
                out.lvalue = LValue{baseReg, *elemType.pointee, true, elemType.arrayLength, AddressMode::ByteArray};
            } else if (base.lvalue.mode == AddressMode::ByteArray) {
                out.lvalue = lvalueFromBytePointer(baseReg, elemType);
            } else {
                out.lvalue = LValue{baseReg, elemType, false, 1,
                                    packedElem ? AddressMode::PackedIndex : scalarAddressMode(elemType)};
            }
        } else {
            if (isArrayType(elemType)) {
                if (!elemType.pointee) error(cur(), "invalid nested array type");
                out.lvalue = LValue{baseReg, *elemType.pointee, true, elemType.arrayLength, AddressMode::ByteArray};
            } else {
                out.lvalue = lvalueFromBytePointer(baseReg, elemType);
            }
        }
        return out;
    }

    Expr applyMember(Expr base, const std::string& fieldName, bool throughPointer) {
        if (throughPointer) {
            base = ensureRValue(base);
            if (!isPointer(base.type) || !base.type.pointee || !isAggregate(*base.type.pointee)) {
                error(cur(), "-> requires a pointer to struct or union");
            }
            CType aggType = *base.type.pointee;
            const AggregateInfo& ag = findAggregate(aggType);
            auto it = ag.fieldByName.find(fieldName);
            if (it == ag.fieldByName.end()) error(cur(), "unknown field: " + fieldName);
            const FieldInfo& f = ag.fields[it->second];
            uint32_t byteOffset = f.offset * 4u + f.byteOffset;
            if (byteOffset != 0) {
                out_.emitMovI(REG_SCRATCH, byteOffset);
                out_.emitBin(OP_ADD, base.reg, REG_SCRATCH, base.reg);
            }
            Expr out;
            out.type = f.type;
            out.isLValue = true;
            if (f.isBitField) {
                out_.emitMovI(REG_SCRATCH, 2u);
                out_.emitBin(OP_USHR, base.reg, REG_SCRATCH, base.reg);
                out.lvalue = LValue{base.reg, f.type, false, 1, AddressMode::BitField};
                out.lvalue.bitOffset = f.bitOffset;
                out.lvalue.bitWidth = f.bitWidth;
            } else if (f.isArray) {
                out_.emitMovI(REG_SCRATCH, 2u);
                out_.emitBin(OP_USHR, base.reg, REG_SCRATCH, base.reg);
                out.lvalue = LValue{base.reg, f.type, true, f.length, AddressMode::Word};
            } else if (f.wordReserved) {
                out_.emitMovI(REG_SCRATCH, 2u);
                out_.emitBin(OP_USHR, base.reg, REG_SCRATCH, base.reg);
                out.lvalue = LValue{base.reg, f.type, false, 1, AddressMode::WordSmall};
            } else {
                out.lvalue = lvalueFromBytePointer(base.reg, f.type);
            }
            return out;
        }

        if (!base.isLValue || !isAggregate(base.lvalue.type)) error(cur(), ". requires a struct or union object");
        const AggregateInfo& ag = findAggregate(base.lvalue.type);
        auto it = ag.fieldByName.find(fieldName);
        if (it == ag.fieldByName.end()) error(cur(), "unknown field: " + fieldName);
        const FieldInfo& f = ag.fields[it->second];
        if (f.offset != 0) {
            out_.emitMovI(REG_SCRATCH, f.offset);
            out_.emitBin(OP_ADD, base.lvalue.addrReg, REG_SCRATCH, base.lvalue.addrReg);
            if (base.lvalue.hasAbsoluteAddr) base.lvalue.absoluteAddr += f.offset;
        }
        if (f.compactScalar) {
            out_.emitMovI(REG_SCRATCH, packedElementsPerWord(f.type));
            out_.emitBin(OP_MUL, base.lvalue.addrReg, REG_SCRATCH, base.lvalue.addrReg);
            uint32_t lane = f.byteOffset / typeSizeBytes(f.type);
            if (lane != 0) {
                out_.emitMovI(REG_SCRATCH, lane);
                out_.emitBin(OP_ADD, base.lvalue.addrReg, REG_SCRATCH, base.lvalue.addrReg);
            }
        }
        base.type = f.type;
        base.lvalue.type = f.type;
        base.lvalue.isArray = f.isArray;
        base.lvalue.length = f.length;
        base.lvalue.mode = f.isBitField ? AddressMode::BitField
            : (f.isArray ? AddressMode::Word : scalarAddressMode(f.type, f.compactScalar, f.wordReserved));
        base.lvalue.bitOffset = f.bitOffset;
        base.lvalue.bitWidth = f.bitWidth;
        return base;
    }

    Expr parsePostfix() {
        Expr e = parsePrimary();
        for (;;) {
            if (match("[")) {
                Expr index = parseExpression();
                expect("]");
                e = applyIndex(e, index);
            } else if (match("(")) {
                e = parseIndirectCallAfterOpenParen(e);
            } else if (match(".")) {
                std::string field = expectIdent();
                e = applyMember(e, field, false);
            } else if (match("->")) {
                std::string field = expectIdent();
                e = applyMember(e, field, true);
            } else if (match("++")) {
                e = emitIncDecLValue(e, true, false);
            } else if (match("--")) {
                e = emitIncDecLValue(e, false, false);
            } else {
                break;
            }
        }
        return e;
    }

    Expr parsePrimary() {
        if (cur().text == "true" || cur().text == "false") {
            bool value = cur().text == "true";
            pos_++;
            Expr e = makeConstExpr(value ? 1u : 0u, makeBoolType());
            return e; // Semantic constantness must not depend on optimization level.
        }

        if (cur().kind == TokKind::Number) {
            Token t = cur();
            pos_++;
            CType type = makeType(TypeKind::Int);
            if (t.numKind == NumKind::Double) {
                type = makeType(TypeKind::Double);
            } else if (t.numKind == NumKind::Float) {
                type = makeType(TypeKind::Float);
            } else if (t.numKind == NumKind::UInt) {
                type = t.literalBits == 64 ? makeIntType(64, true) : makeType(TypeKind::UInt);
            } else {
                type = t.literalBits == 64 ? makeIntType(64, false) : makeType(TypeKind::Int);
            }
            Expr e = isWideScalar(type) ? makeConstExpr64(t.u64value, type) : makeConstExpr(t.uvalue, type);
            return e;
        }

        if (cur().kind == TokKind::String) {
            Token token = cur();
            std::string value = consumeConcatenatedStringLiteral();
            return makeStringLiteralExpr(token, value);
        }

        if (match("(")) {
            Expr r = parseExpression();
            expect(")");
            return r;
        }

        if (cur().kind == TokKind::Ident) {
            std::string name = expectIdent();
            if (match("(")) {
                const VarInfo* variable = findVisibleVarInfoPtr(name);
                if (variable && isPointer(variable->type) && variable->type.pointee &&
                    isFunctionType(*variable->type.pointee)) {
                    return parseIndirectCallAfterOpenParen(makeVarExpr(name));
                }
                return parseValueCallAfterOpenParen(name);
            }
            auto enumIt = enumConstants_.find(name);
            if (enumIt != enumConstants_.end()) return enumIt->second;
            auto function = functions_.find(name);
            if (function != functions_.end() && function->second.signatureKnown) {
                std::vector<CType> params = function->second.paramTypes;
                CType functionType = makeFunctionType(function->second.returnType, params,
                                                      function->second.isVariadic);
                hasIndirectCall_ = true;
                int address = allocTemp();
                out_.emitMovILabel(address, functionLabel(name));
                return Expr{address, makePointer(functionType)};
            }
            return makeVarExpr(name);
        }

        error(cur(), "expected expression, got '" + cur().text + "'");
    }

    Expr parseFilePathValueBuiltin(const std::string& name, Opcode op,
                                   uint32_t defaultStorage, bool explicitStorage) {
        SdArrayBuffer path = requireSdCharArray(parseExpressionNoComma(), (name + " path").c_str());
        Expr storage;
        if (explicitStorage) {
            expect(",");
            storage = requireUInt(parseExpressionNoComma(), (name + " storage").c_str());
        } else {
            storage = makeUIntConst(defaultStorage);
        }
        expect(")");
        Expr pathLen = makeUIntConst(path.length);

        int dst = allocTemp();
        out_.emitFilePathOp(op, path.base.reg, pathLen.reg, storage.reg, dst);
        freeExpr(pathLen);
        freeExpr(storage);
        freeExpr(path.base);
        return Expr{dst, makeType(TypeKind::UInt)};
    }

    Expr parseFileTransferBuiltin(const std::string& name, Opcode op,
                                  uint32_t defaultStorage, bool explicitStorage) {
        SdArrayBuffer path = requireSdCharArray(parseExpressionNoComma(), (name + " path").c_str());
        expect(",");
        SdArrayBuffer mem = requireSdCharArray(parseExpressionNoComma(), (name + " memory buffer").c_str());
        expect(",");
        Expr fileOffset = requireUInt(parseExpressionNoComma(), (name + " file offset").c_str());
        Expr storage;
        if (explicitStorage) {
            expect(",");
            storage = requireUInt(parseExpressionNoComma(), (name + " storage").c_str());
        } else {
            storage = makeUIntConst(defaultStorage);
        }
        expect(")");
        Expr pathLen = makeUIntConst(path.length);
        Expr byteLen = makeUIntConst(mem.length);
        emitWordAddressToByteAddress(mem.base.reg);

        int dst = allocTemp();
        out_.emitFileTransfer(op, path.base.reg, pathLen.reg, storage.reg, byteLen.reg, mem.base.reg, fileOffset.reg, dst);
        freeExpr(fileOffset);
        freeExpr(byteLen);
        freeExpr(mem.base);
        freeExpr(pathLen);
        freeExpr(storage);
        freeExpr(path.base);
        return Expr{dst, makeType(TypeKind::UInt)};
    }

    Expr parseFileTransferBytesBuiltin(const std::string& name, Opcode op,
                                       uint32_t defaultStorage, bool explicitStorage) {
        SdArrayBuffer path = requireSdCharArray(parseExpressionNoComma(), (name + " path").c_str());
        expect(",");
        Expr memByteAddress = requireFileByteAddress(parseExpressionNoComma(), (name + " memory byte address").c_str());
        expect(",");
        Expr fileOffset = requireUInt(parseExpressionNoComma(), (name + " file offset").c_str());
        expect(",");
        Expr byteLen = requireUInt(parseExpressionNoComma(), (name + " byte length").c_str());
        Expr storage;
        if (explicitStorage) {
            expect(",");
            storage = requireUInt(parseExpressionNoComma(), (name + " storage").c_str());
        } else {
            storage = makeUIntConst(defaultStorage);
        }
        expect(")");
        Expr pathLen = makeUIntConst(path.length);

        int dst = allocTemp();
        out_.emitFileTransfer(op, path.base.reg, pathLen.reg, storage.reg, byteLen.reg, memByteAddress.reg, fileOffset.reg, dst);
        freeExpr(pathLen);
        freeExpr(storage);
        freeExpr(byteLen);
        freeExpr(fileOffset);
        freeExpr(memByteAddress);
        freeExpr(path.base);
        return Expr{dst, makeType(TypeKind::UInt)};
    }

    Expr parseFileTransferAtBuiltin(const std::string& name, Opcode op,
                                    uint32_t defaultStorage, bool explicitStorage) {
        SdArrayBuffer path = requireSdCharArray(parseExpressionNoComma(), (name + " path").c_str());
        expect(",");
        Expr memByteAddress = requireFileByteAddress(parseExpressionNoComma(), (name + " memory buffer").c_str());
        expect(",");
        Expr memOffset = requireUInt(parseExpressionNoComma(), (name + " memory byte offset").c_str());
        out_.emitBin(OP_ADD, memByteAddress.reg, memOffset.reg, memByteAddress.reg);
        freeExpr(memOffset);
        expect(",");
        Expr fileOffset = requireUInt(parseExpressionNoComma(), (name + " file offset").c_str());
        expect(",");
        Expr byteLen = requireUInt(parseExpressionNoComma(), (name + " byte length").c_str());
        Expr storage;
        if (explicitStorage) {
            expect(",");
            storage = requireUInt(parseExpressionNoComma(), (name + " storage").c_str());
        } else {
            storage = makeUIntConst(defaultStorage);
        }
        expect(")");
        Expr pathLen = makeUIntConst(path.length);

        int dst = allocTemp();
        out_.emitFileTransfer(op, path.base.reg, pathLen.reg, storage.reg, byteLen.reg, memByteAddress.reg, fileOffset.reg, dst);
        freeExpr(pathLen);
        freeExpr(storage);
        freeExpr(byteLen);
        freeExpr(fileOffset);
        freeExpr(memByteAddress);
        freeExpr(path.base);
        return Expr{dst, makeType(TypeKind::UInt)};
    }

    Expr parseDirEntryBuiltin(const std::string& name, uint32_t defaultStorage, bool explicitStorage) {
        SdArrayBuffer dir = requireSdCharArray(parseExpressionNoComma(), (name + " directory path").c_str());
        expect(",");
        Expr entryIndex = requireUInt(parseExpressionNoComma(), (name + " entry index").c_str());
        expect(",");
        SdArrayBuffer output = requireSdCharArray(parseExpressionNoComma(), (name + " output buffer").c_str());
        expect(",");
        Expr nameLenOut = parseAssignment();
        if (!nameLenOut.isLValue || nameLenOut.lvalue.isArray || isAggregate(nameLenOut.lvalue.type)) {
            error(cur(), name + " name length output must be a scalar lvalue");
        }
        expect(",");
        Expr typeOut = parseAssignment();
        if (!typeOut.isLValue || typeOut.lvalue.isArray || isAggregate(typeOut.lvalue.type)) {
            error(cur(), name + " type output must be a scalar lvalue");
        }
        Expr storage;
        if (explicitStorage) {
            expect(",");
            storage = requireUInt(parseExpressionNoComma(), (name + " storage").c_str());
        } else {
            storage = makeUIntConst(defaultStorage);
        }
        expect(")");

        int nameLenReg = allocTemp();
        int typeReg = allocTemp();
        int statusReg = allocTemp();
        Expr dirLen = makeUIntConst(dir.length);
        Expr outputMaxLen = makeUIntConst(output.length);
        out_.emitDirEntry(dir.base.reg, dirLen.reg, storage.reg, entryIndex.reg, output.base.reg,
                          outputMaxLen.reg, nameLenReg, typeReg, statusReg);

        emitStoreLValue(nameLenOut.lvalue, Expr{nameLenReg, makeType(TypeKind::UInt)});
        emitStoreLValue(typeOut.lvalue, Expr{typeReg, makeType(TypeKind::UInt)});

        freeLValue(typeOut.lvalue);
        freeLValue(nameLenOut.lvalue);
        freeTemp(typeReg);
        freeTemp(nameLenReg);
        freeExpr(outputMaxLen);
        freeExpr(dirLen);
        freeExpr(storage);
        freeExpr(output.base);
        freeExpr(entryIndex);
        freeExpr(dir.base);
        return Expr{statusReg, makeType(TypeKind::UInt)};
    }

    bool shouldInlineFunctionCall(const std::string& name, const FunctionInfo& info, const std::vector<Expr>& args) const {
        if (info.isVariadic) return false;
        if (isAggregate(info.returnType)) return false;
        if (isWideScalar(info.returnType)) return false;
        for (const CType& t : info.paramTypes) if (isWideScalar(t)) return false;
        for (const CType& t : info.paramTypes) if (isAggregate(t)) return false;
        for (const Expr& arg : args) if (isWideScalar(arg.type) || isAggregate(arg.type)) return false;
        return info.inlineCandidate &&
               optimizationLevel_ >= 2 &&
               name != currentFunction_ &&
               info.paramTypes.size() == args.size();
    }

    Expr emitInlineFunctionCall(const FunctionInfo& info, std::vector<Expr>& args) {
        std::unordered_map<std::string, InlineArg> scope;
        for (size_t i = 0; i < info.paramNames.size(); ++i) {
            scope[info.paramNames[i]] = InlineArg{args[i]};
        }

        size_t savedPos = pos_;
        inlineArgScopes_.push_back(std::move(scope));
        pos_ = info.inlineExprStart;
        Expr result = parseExpression();
        if (pos_ != info.inlineExprEnd) {
            error(toks_[pos_], "inline function expression did not end where expected");
        }
        pos_ = savedPos;
        inlineArgScopes_.pop_back();

        result = convertExpr(result, info.returnType);
        for (Expr arg : args) freeExpr(arg);
        return result;
    }

    Expr parseIndirectCallAfterOpenParen(Expr callee) {
        hasIndirectCall_ = true;
        callee = ensureRValue(callee);
        if (!isPointer(callee.type) || !callee.type.pointee ||
            !isFunctionType(*callee.type.pointee) || !callee.type.pointee->pointee) {
            error(cur(), "called expression is not a function pointer");
        }
        CType functionType = *callee.type.pointee;
        CType returnType = *functionType.pointee;

        std::vector<int> saved = liveTempRegs();
        saved.erase(std::remove(saved.begin(), saved.end(), callee.reg), saved.end());
        SavedExpr savedCallee = saveExprAcrossNestedParse(callee);
        std::vector<SavedExpr> savedArgs;
        if (!match(")")) {
            do {
                Expr arg = parseExpressionNoComma();
                size_t index = savedArgs.size();
                if (index < functionType.paramTypes.size()) {
                    arg = convertExpr(arg, functionType.paramTypes[index]);
                }
                savedArgs.push_back(saveExprAcrossNestedParse(arg));
            } while (match(","));
            expect(")");
        }
        if ((!functionType.isVariadic && savedArgs.size() != functionType.paramTypes.size()) ||
            (functionType.isVariadic && savedArgs.size() < functionType.paramTypes.size())) {
            error(cur(), "wrong number of arguments for function pointer call");
        }
        if (functionType.isVariadic && savedArgs.size() > functionType.paramTypes.size()) {
            for (size_t i = functionType.paramTypes.size(); i < savedArgs.size(); ++i) {
                discardSavedExpr(std::move(savedArgs[i]));
            }
            savedArgs.resize(functionType.paramTypes.size());
        }

        bool returnsAggregate = isAggregate(returnType);
        uint32_t aggregateReturnOffset = 0;
        for (int r : saved) out_.emitPush(r);
        uint32_t argWords = 0;
        if (returnsAggregate) {
            aggregateReturnOffset = allocFrameSlots(typeSize(returnType));
            int aggregateReturnAddr = allocTemp();
            emitAddressForFrameOffset(static_cast<int32_t>(aggregateReturnOffset), aggregateReturnAddr);
            out_.emitPush(aggregateReturnAddr);
            freeTemp(aggregateReturnAddr);
            ++argWords;
        }
        for (SavedExpr& savedArg : savedArgs) {
            Expr arg = restoreExprAfterNestedParse(std::move(savedArg));
            argWords += emitPushArgument(arg);
            freeExpr(arg);
        }

        std::string returnLabel = newLabel("indirect_return");
        out_.emitMovILabel(REG_SCRATCH, returnLabel);
        out_.emitPush(REG_SCRATCH);
        callee = restoreExprAfterNestedParse(std::move(savedCallee));
        out_.emitJmpI(callee.reg);
        out_.markLabel(returnLabel);
        freeExpr(callee);

        if (argWords != 0) {
            out_.emitMovI(REG_SCRATCH, argWords);
            out_.emitBin(OP_SUB, REG_SP, REG_SCRATCH, REG_SP);
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) out_.emitPop(*it);

        if (isVoidType(returnType)) return Expr{-1, returnType};
        if (returnsAggregate) {
            int resultAddr = allocTemp();
            emitAddressForFrameOffset(static_cast<int32_t>(aggregateReturnOffset), resultAddr);
            Expr result;
            result.type = returnType;
            result.isLValue = true;
            result.lvalue = LValue{resultAddr, returnType, false, 1, AddressMode::Word};
            return result;
        }
        int result = allocTemp();
        if (isWideScalar(returnType)) {
            int resultHi = allocTemp();
            out_.emitMov(REG_RET_HI, resultHi);
            out_.emitMov(REG_RET, result);
            return Expr{result, resultHi, returnType};
        }
        out_.emitMov(REG_RET, result);
        return Expr{result, returnType};
    }

    Expr parseValueCallAfterOpenParen(const std::string& name) {
        if (name == "vmByteAddress" || name == "vmWordAddress") {
            Expr address = ensureRValue(parseExpressionNoComma());
            if (!isPointer(address.type)) error(cur(), name + " requires a pointer argument");
            expect(")");
            if (name == "vmWordAddress") {
                out_.emitMovI(REG_SCRATCH, 2u);
                out_.emitBin(OP_USHR, address.reg, REG_SCRATCH, address.reg);
            }
            address.type = makeType(TypeKind::UInt);
            return address;
        }
        if (name == "millis") {
            expect(")");
            int r = allocTemp();
            out_.emitMovMs(r);
            return Expr{r, makeType(TypeKind::UInt)};
        }
        if (name == "random" || name == "rand32") {
            expect(")");
            int r = allocTemp();
            out_.emitU8(OP_MOVRNDI);
            out_.emitU8(static_cast<uint8_t>(r));
            return Expr{r, makeType(TypeKind::UInt)};
        }
        if (name == "sdMount" || name == "sdmount") {
            expect(")");
            int r = allocTemp();
            out_.emitSdMount(r);
            return Expr{r, makeType(TypeKind::Int)};
        }
        if (name == "renderStat") {
            Expr stat = requireUInt(parseExpressionNoComma(), "renderStat index");
            expect(")");
            int r = allocTemp();
            out_.emitRenderStat(stat.reg, r);
            freeExpr(stat);
            return Expr{r, makeType(TypeKind::UInt)};
        }
        if (name == "sin" || name == "sinf" || name == "cos" || name == "cosf") {
            Expr angle = convertExpr(parseExpressionNoComma(), makeType(TypeKind::Float));
            expect(")");
            out_.emitUnary((name == "sin" || name == "sinf") ? OP_SINF : OP_COSF, angle.reg, angle.reg);
            angle.type = makeType(TypeKind::Float);
            return angle;
        }
        if (name == "sdFileExists" || name == "sdFileExist") {
            return parseFilePathValueBuiltin(name, OP_FILE_EXIST, 1, false);
        }
        if (name == "sdFileMake" || name == "sdFileCreate") {
            return parseFilePathValueBuiltin(name, OP_FILE_MAKE, 1, false);
        }
        if (name == "sdFileDelete" || name == "sdFileDel") {
            return parseFilePathValueBuiltin(name, OP_FILE_DEL, 1, false);
        }
        if (name == "sdFileSize") {
            return parseFilePathValueBuiltin(name, OP_FILE_SIZE, 1, false);
        }
        if (name == "sdDirMake" || name == "sdDirCreate" || name == "sdMkdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_MAKE, 1, false);
        }
        if (name == "sdDirDelete" || name == "sdDirDel" || name == "sdRmdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_DEL, 1, false);
        }
        if (name == "sdFileRead") {
            return parseFileTransferBuiltin(name, OP_FILE_RD, 1, false);
        }
        if (name == "sdFileWrite") {
            return parseFileTransferBuiltin(name, OP_FILE_WR, 1, false);
        }
        if (name == "sdFileReadBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_RD, 1, false);
        }
        if (name == "sdFileWriteBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_WR, 1, false);
        }
        if (name == "sdFileReadAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_RD, 1, false);
        }
        if (name == "sdFileWriteAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_WR, 1, false);
        }
        if (name == "sdDirEntry") {
            return parseDirEntryBuiltin(name, 1, false);
        }
        if (name == "fsFileExists" || name == "fsFileExist") {
            return parseFilePathValueBuiltin(name, OP_FILE_EXIST, 0, false);
        }
        if (name == "fsFileMake" || name == "fsFileCreate") {
            return parseFilePathValueBuiltin(name, OP_FILE_MAKE, 0, false);
        }
        if (name == "fsFileDelete" || name == "fsFileDel") {
            return parseFilePathValueBuiltin(name, OP_FILE_DEL, 0, false);
        }
        if (name == "fsFileSize") {
            return parseFilePathValueBuiltin(name, OP_FILE_SIZE, 0, false);
        }
        if (name == "fsDirMake" || name == "fsDirCreate" || name == "fsMkdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_MAKE, 0, false);
        }
        if (name == "fsDirDelete" || name == "fsDirDel" || name == "fsRmdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_DEL, 0, false);
        }
        if (name == "fsFileRead") {
            return parseFileTransferBuiltin(name, OP_FILE_RD, 0, false);
        }
        if (name == "fsFileWrite") {
            return parseFileTransferBuiltin(name, OP_FILE_WR, 0, false);
        }
        if (name == "fsFileReadBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_RD, 0, false);
        }
        if (name == "fsFileWriteBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_WR, 0, false);
        }
        if (name == "fsFileReadAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_RD, 0, false);
        }
        if (name == "fsFileWriteAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_WR, 0, false);
        }
        if (name == "fsDirEntry") {
            return parseDirEntryBuiltin(name, 0, false);
        }
        if (name == "fileExists" || name == "fileExist") {
            return parseFilePathValueBuiltin(name, OP_FILE_EXIST, 0, true);
        }
        if (name == "fileMake" || name == "fileCreate") {
            return parseFilePathValueBuiltin(name, OP_FILE_MAKE, 0, true);
        }
        if (name == "fileDelete" || name == "fileDel") {
            return parseFilePathValueBuiltin(name, OP_FILE_DEL, 0, true);
        }
        if (name == "fileSize") {
            return parseFilePathValueBuiltin(name, OP_FILE_SIZE, 0, true);
        }
        if (name == "dirMake" || name == "dirCreate" || name == "mkdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_MAKE, 0, true);
        }
        if (name == "dirDelete" || name == "dirDel" || name == "rmdir") {
            return parseFilePathValueBuiltin(name, OP_DIR_DEL, 0, true);
        }
        if (name == "fileRead") {
            return parseFileTransferBuiltin(name, OP_FILE_RD, 0, true);
        }
        if (name == "fileWrite") {
            return parseFileTransferBuiltin(name, OP_FILE_WR, 0, true);
        }
        if (name == "fileReadBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_RD, 0, true);
        }
        if (name == "fileWriteBytes") {
            return parseFileTransferBytesBuiltin(name, OP_FILE_WR, 0, true);
        }
        if (name == "fileReadAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_RD, 0, true);
        }
        if (name == "fileWriteAt") {
            return parseFileTransferAtBuiltin(name, OP_FILE_WR, 0, true);
        }
        if (name == "dirEntry") {
            return parseDirEntryBuiltin(name, 0, true);
        }

        std::vector<int> saved = liveTempRegs();
        auto fit = functions_.find(name);
        bool known = (fit != functions_.end() && fit->second.signatureKnown);
        std::vector<SavedExpr> savedArgs;
        bool anySpilledArg = false;
        if (!match(")")) {
            do {
                Expr arg = parseExpressionNoComma();
                size_t index = savedArgs.size();
                CType target = known && index < fit->second.paramTypes.size()
                    ? fit->second.paramTypes[index] : arg.type;
                arg = convertExpr(arg, target);
                SavedExpr savedArg = saveExprAcrossNestedParse(arg);
                anySpilledArg = anySpilledArg || savedExprUsesFrame(savedArg);
                savedArgs.push_back(std::move(savedArg));
            } while (match(","));
            expect(")");
        }

        if (known && ((!fit->second.isVariadic && fit->second.paramTypes.size() != savedArgs.size()) ||
                      (fit->second.isVariadic && savedArgs.size() < fit->second.paramTypes.size()))) {
            error(cur(), "wrong number of arguments for function: " + name);
        }

        // There is not yet a va_list/va_arg surface. Extra arguments still
        // evaluate for side effects, while fixed parameters retain their
        // existing stack offsets.
        if (known && fit->second.isVariadic && savedArgs.size() > fit->second.paramTypes.size()) {
            for (size_t i = fit->second.paramTypes.size(); i < savedArgs.size(); ++i) {
                discardSavedExpr(std::move(savedArgs[i]));
            }
            savedArgs.resize(fit->second.paramTypes.size());
        }

        std::vector<Expr> args;
        if (!anySpilledArg) {
            for (SavedExpr& savedArg : savedArgs) args.push_back(savedArg.value);
        }
        if (!anySpilledArg && known && shouldInlineFunctionCall(name, fit->second, args)) {
            return emitInlineFunctionCall(fit->second, args);
        }

        bool returnsAggregate = known && isAggregate(fit->second.returnType);
        uint32_t aggregateReturnOffset = 0;
        int aggregateReturnAddr = -1;

        for (int r : saved) out_.emitPush(r);
        uint32_t argWords = 0;
        if (returnsAggregate) {
            aggregateReturnOffset = allocFrameSlots(typeSize(fit->second.returnType));
            aggregateReturnAddr = allocTemp();
            emitAddressForFrameOffset(static_cast<int32_t>(aggregateReturnOffset), aggregateReturnAddr);
            out_.emitPush(aggregateReturnAddr);
            freeTemp(aggregateReturnAddr);
            aggregateReturnAddr = -1;
            argWords += 1;
        }
        if (anySpilledArg) {
            for (SavedExpr& savedArg : savedArgs) {
                Expr arg = restoreExprAfterNestedParse(std::move(savedArg));
                argWords += emitPushArgument(arg);
                freeExpr(arg);
            }
        } else {
            for (Expr& arg : args) {
                argWords += emitPushArgument(arg);
                freeExpr(arg);
            }
        }

        if (!currentFunction_.empty()) {
            uint32_t transient = static_cast<uint32_t>(saved.size()) + argWords;
            callSites_.push_back(CallSiteInfo{currentFunction_, name, transient});
        }
        out_.emitCall(functionLabel(name));
        if (argWords != 0) {
            out_.emitMovI(REG_SCRATCH, argWords);
            out_.emitBin(OP_SUB, REG_SP, REG_SCRATCH, REG_SP);
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            out_.emitPop(*it);
        }
        CType ret = known ? fit->second.returnType : makeType(TypeKind::Int);
        if (isAggregate(ret)) {
            int resultAddr = allocTemp();
            emitAddressForFrameOffset(static_cast<int32_t>(aggregateReturnOffset), resultAddr);
            Expr result;
            result.type = ret;
            result.isLValue = true;
            result.lvalue = LValue{resultAddr, ret, false, 1, AddressMode::Word};
            return result;
        }
        int result = allocTemp();
        if (isWideScalar(ret)) {
            int resultHi = allocTemp();
            out_.emitMov(REG_RET_HI, resultHi);
            out_.emitMov(REG_RET, result);
            return Expr{result, resultHi, ret};
        }
        out_.emitMov(REG_RET, result);
        return Expr{result, ret};
    }
};

// ----------------------------- output helpers -----------------------------

static constexpr uint8_t PROGRAM_MAGIC[4] = {0x04, 0x08, 0x0F, 0x10};
static constexpr size_t PROGRAM_NAME_OFFSET = 4;
static constexpr size_t PROGRAM_NAME_FIELD_BYTES = 50;
static constexpr size_t PROGRAM_NAME_END_OFFSET = PROGRAM_NAME_OFFSET + PROGRAM_NAME_FIELD_BYTES - 1;
static constexpr size_t PROGRAM_ICON_BYTES = 16384;
static constexpr size_t PROGRAM_MEMORY_BYTES = 4;
static constexpr size_t PROGRAM_HEADER_BYTES =
    4 + PROGRAM_NAME_FIELD_BYTES + PROGRAM_ICON_BYTES + PROGRAM_MEMORY_BYTES;

static void writeBinary(const std::string& path, const std::vector<uint8_t>& code) {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw CompileError("could not open output file: " + path);
    f.write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code.size()));
}

static void writeHex(const std::string& path, const std::vector<uint8_t>& code) {
    std::ofstream f(path);
    if (!f) throw CompileError("could not open hex output file: " + path);
    for (size_t i = 0; i < code.size(); ++i) {
        if (i % 16 == 0) f << std::setw(6) << std::setfill('0') << std::hex << i << ": ";
        f << std::setw(2) << std::setfill('0') << std::hex << static_cast<int>(code[i]);
        if (i % 16 == 15 || i + 1 == code.size()) f << "\n";
        else f << " ";
    }
}

static void writeArrayHeader(const std::string& path, const std::vector<uint8_t>& code, const std::string& name) {
    std::ofstream f(path);
    if (!f) throw CompileError("could not open array output file: " + path);
    f << "#pragma once\n";
    f << "#include <stdint.h>\n\n";
    f << "static const uint32_t " << name << "_len = " << code.size() << ";\n";
    f << "static const uint8_t " << name << "[] = {\n    ";
    for (size_t i = 0; i < code.size(); ++i) {
        f << "0x" << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(code[i]);
        if (i + 1 != code.size()) f << ", ";
        if (i % 12 == 11 && i + 1 != code.size()) f << "\n    ";
    }
    f << "\n};\n";
}

static bool tokensNeedSoftDouble(const std::vector<Token>& toks) {
    for (const Token& t : toks) {
        if (t.text == "double" || (t.kind == TokKind::Number && t.numKind == NumKind::Double)) return true;
    }
    return false;
}

static const char* softDoubleSupportSource() {
    return R"TC(

uint64 __vmcc_d_hi;
uint64 __vmcc_d_lo;
uint64 __vmcc_d_rem;

uint64 __vmcc_d_sign_bits(int sign)
{
    if (sign != 0) return 0x8000000000000000ULL;
    return 0ULL;
}

uint64 __vmcc_d_qnan()
{
    return 0x7FF8000000000000ULL;
}

uint64 __vmcc_d_abs(uint64 a)
{
    return a & 0x7FFFFFFFFFFFFFFFULL;
}

int __vmcc_d_is_nan(uint64 a)
{
    uint64 e = a & 0x7FF0000000000000ULL;
    uint64 f = a & 0x000FFFFFFFFFFFFFULL;
    return e == 0x7FF0000000000000ULL && f != 0ULL;
}

uint64 __vmcc_d_shr_jam64(uint64 v, int dist)
{
    if (dist <= 0) return v;
    if (dist < 64)
    {
        uint64 mask = (1ULL << (uint)dist) - 1ULL;
        uint64 sticky = v & mask;
        v = v >> (uint)dist;
        if (sticky != 0ULL) v = v | 1ULL;
        return v;
    }
    if (v != 0ULL) return 1ULL;
    return 0ULL;
}

uint64 __vmcc_d_pack(int sign, int exp, uint64 mantExt)
{
    uint64 signBits = __vmcc_d_sign_bits(sign);
    if (mantExt == 0ULL) return signBits;

    while (mantExt >= 0x0100000000000000ULL)
    {
        if ((mantExt & 1ULL) != 0ULL) mantExt = (mantExt >> 1) | 1ULL;
        else mantExt = mantExt >> 1;
        exp = exp + 1;
    }
    while (mantExt < 0x0080000000000000ULL && exp > -1075)
    {
        mantExt = mantExt << 1;
        exp = exp - 1;
    }
    if (exp < -1022)
    {
        mantExt = __vmcc_d_shr_jam64(mantExt, -1022 - exp);
        exp = -1022;
    }

    uint64 mant = mantExt >> 3;
    uint64 round = mantExt & 7ULL;
    if (round > 4ULL || (round == 4ULL && (mant & 1ULL) != 0ULL)) mant = mant + 1ULL;
    if (mant >= 0x0020000000000000ULL)
    {
        mant = mant >> 1;
        exp = exp + 1;
    }
    if (exp > 1023) return signBits | 0x7FF0000000000000ULL;
    if (exp <= -1022)
    {
        if (mant >= 0x0010000000000000ULL) return signBits | 0x0010000000000000ULL;
        return signBits | (mant & 0x000FFFFFFFFFFFFFULL);
    }
    return signBits | (((uint64)(exp + 1023)) << 52) | (mant & 0x000FFFFFFFFFFFFFULL);
}

uint64 __vmcc_d_add(uint64 a, uint64 b)
{
    int signA = (int)(a >> 63);
    int signB = (int)(b >> 63);
    int expA = (int)((a >> 52) & 0x7FFULL);
    int expB = (int)((b >> 52) & 0x7FFULL);
    uint64 fracA = a & 0x000FFFFFFFFFFFFFULL;
    uint64 fracB = b & 0x000FFFFFFFFFFFFFULL;

    if (expA == 2047)
    {
        if (fracA != 0ULL) return __vmcc_d_qnan();
        if (expB == 2047 && fracB != 0ULL) return __vmcc_d_qnan();
        if (expB == 2047 && fracB == 0ULL && signA != signB) return __vmcc_d_qnan();
        return a;
    }
    if (expB == 2047)
    {
        if (fracB != 0ULL) return __vmcc_d_qnan();
        return b;
    }
    if (__vmcc_d_abs(a) == 0ULL) return b;
    if (__vmcc_d_abs(b) == 0ULL) return a;

    uint64 sigA;
    uint64 sigB;
    if (expA == 0)
    {
        expA = -1022;
        sigA = fracA;
        while (sigA < 0x0010000000000000ULL)
        {
            sigA = sigA << 1;
            expA = expA - 1;
        }
    }
    else
    {
        expA = expA - 1023;
        sigA = fracA | 0x0010000000000000ULL;
    }
    if (expB == 0)
    {
        expB = -1022;
        sigB = fracB;
        while (sigB < 0x0010000000000000ULL)
        {
            sigB = sigB << 1;
            expB = expB - 1;
        }
    }
    else
    {
        expB = expB - 1023;
        sigB = fracB | 0x0010000000000000ULL;
    }

    uint64 mantA = sigA << 3;
    uint64 mantB = sigB << 3;
    int expZ = expA;
    if (expA > expB)
    {
        mantB = __vmcc_d_shr_jam64(mantB, expA - expB);
        expZ = expA;
    }
    else if (expB > expA)
    {
        mantA = __vmcc_d_shr_jam64(mantA, expB - expA);
        expZ = expB;
    }

    if (signA == signB) return __vmcc_d_pack(signA, expZ, mantA + mantB);
    if (mantA == mantB) return 0ULL;
    if (mantA > mantB) return __vmcc_d_pack(signA, expZ, mantA - mantB);
    return __vmcc_d_pack(signB, expZ, mantB - mantA);
}

uint64 __vmcc_d_sub(uint64 a, uint64 b)
{
    return __vmcc_d_add(a, b ^ 0x8000000000000000ULL);
}

void __vmcc_d_mul_to_128(uint64 a, uint64 b)
{
    __vmcc_d_hi = 0ULL;
    __vmcc_d_lo = 0ULL;
    uint64 addHi = 0ULL;
    uint64 addLo = a;
    while (b != 0ULL)
    {
        if ((b & 1ULL) != 0ULL)
        {
            uint64 oldLo = __vmcc_d_lo;
            __vmcc_d_lo = __vmcc_d_lo + addLo;
            __vmcc_d_hi = __vmcc_d_hi + addHi;
            if (__vmcc_d_lo < oldLo) __vmcc_d_hi = __vmcc_d_hi + 1ULL;
        }
        b = b >> 1;
        uint64 carry = addLo >> 63;
        addLo = addLo << 1;
        addHi = (addHi << 1) | carry;
    }
}

uint64 __vmcc_d_shr128_jam(int dist)
{
    if (dist <= 0) return __vmcc_d_lo;
    if (dist < 64)
    {
        uint64 mask = (1ULL << (uint)dist) - 1ULL;
        uint64 sticky = __vmcc_d_lo & mask;
        uint64 r = (__vmcc_d_hi << (uint)(64 - dist)) | (__vmcc_d_lo >> (uint)dist);
        if (sticky != 0ULL) r = r | 1ULL;
        return r;
    }
    if (dist < 128)
    {
        uint64 maskHi = (1ULL << (uint)(dist - 64)) - 1ULL;
        uint64 stickyHi = __vmcc_d_lo;
        uint64 rHi = __vmcc_d_hi >> (uint)(dist - 64);
        if ((__vmcc_d_hi & maskHi) != 0ULL) stickyHi = 1ULL;
        if (stickyHi != 0ULL) rHi = rHi | 1ULL;
        return rHi;
    }
    if (__vmcc_d_hi != 0ULL || __vmcc_d_lo != 0ULL) return 1ULL;
    return 0ULL;
}

uint64 __vmcc_d_mul(uint64 a, uint64 b)
{
    int sign = (int)((a ^ b) >> 63);
    int expA = (int)((a >> 52) & 0x7FFULL);
    int expB = (int)((b >> 52) & 0x7FFULL);
    uint64 fracA = a & 0x000FFFFFFFFFFFFFULL;
    uint64 fracB = b & 0x000FFFFFFFFFFFFFULL;

    if (expA == 2047)
    {
        if (fracA != 0ULL) return __vmcc_d_qnan();
        if ((b & 0x7FFFFFFFFFFFFFFFULL) == 0ULL) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign) | 0x7FF0000000000000ULL;
    }
    if (expB == 2047)
    {
        if (fracB != 0ULL) return __vmcc_d_qnan();
        if ((a & 0x7FFFFFFFFFFFFFFFULL) == 0ULL) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign) | 0x7FF0000000000000ULL;
    }
    if ((a & 0x7FFFFFFFFFFFFFFFULL) == 0ULL || (b & 0x7FFFFFFFFFFFFFFFULL) == 0ULL) return __vmcc_d_sign_bits(sign);

    uint64 sigA;
    uint64 sigB;
    if (expA == 0)
    {
        expA = -1022;
        sigA = fracA;
        while (sigA < 0x0010000000000000ULL)
        {
            sigA = sigA << 1;
            expA = expA - 1;
        }
    }
    else
    {
        expA = expA - 1023;
        sigA = fracA | 0x0010000000000000ULL;
    }
    if (expB == 0)
    {
        expB = -1022;
        sigB = fracB;
        while (sigB < 0x0010000000000000ULL)
        {
            sigB = sigB << 1;
            expB = expB - 1;
        }
    }
    else
    {
        expB = expB - 1023;
        sigB = fracB | 0x0010000000000000ULL;
    }

    __vmcc_d_mul_to_128(sigA, sigB);
    int expZ = expA + expB;
    int shift = 49;
    if ((__vmcc_d_hi & 0x0000020000000000ULL) != 0ULL)
    {
        expZ = expZ + 1;
        shift = 50;
    }
    return __vmcc_d_pack(sign, expZ, __vmcc_d_shr128_jam(shift));
}

uint64 __vmcc_d_div128_by64(uint64 hi, uint64 lo, uint64 den)
{
    uint64 q = 0ULL;
    uint64 rem = 0ULL;
    int i = 127;
    while (i >= 0)
    {
        rem = rem << 1;
        if (i >= 64)
        {
            if (((hi >> (uint)(i - 64)) & 1ULL) != 0ULL) rem = rem | 1ULL;
        }
        else
        {
            if (((lo >> (uint)i) & 1ULL) != 0ULL) rem = rem | 1ULL;
        }
        if (rem >= den)
        {
            rem = rem - den;
            if (i < 64) q = q | (1ULL << (uint)i);
        }
        i = i - 1;
    }
    __vmcc_d_rem = rem;
    return q;
}

uint64 __vmcc_d_div(uint64 a, uint64 b)
{
    int sign = (int)((a ^ b) >> 63);
    int expA = (int)((a >> 52) & 0x7FFULL);
    int expB = (int)((b >> 52) & 0x7FFULL);
    uint64 fracA = a & 0x000FFFFFFFFFFFFFULL;
    uint64 fracB = b & 0x000FFFFFFFFFFFFFULL;
    uint64 absA = a & 0x7FFFFFFFFFFFFFFFULL;
    uint64 absB = b & 0x7FFFFFFFFFFFFFFFULL;

    if (expA == 2047)
    {
        if (fracA != 0ULL) return __vmcc_d_qnan();
        if (expB == 2047) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign) | 0x7FF0000000000000ULL;
    }
    if (expB == 2047)
    {
        if (fracB != 0ULL) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign);
    }
    if (absB == 0ULL)
    {
        if (absA == 0ULL) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign) | 0x7FF0000000000000ULL;
    }
    if (absA == 0ULL) return __vmcc_d_sign_bits(sign);

    uint64 sigA;
    uint64 sigB;
    if (expA == 0)
    {
        expA = -1022;
        sigA = fracA;
        while (sigA < 0x0010000000000000ULL)
        {
            sigA = sigA << 1;
            expA = expA - 1;
        }
    }
    else
    {
        expA = expA - 1023;
        sigA = fracA | 0x0010000000000000ULL;
    }
    if (expB == 0)
    {
        expB = -1022;
        sigB = fracB;
        while (sigB < 0x0010000000000000ULL)
        {
            sigB = sigB << 1;
            expB = expB - 1;
        }
    }
    else
    {
        expB = expB - 1023;
        sigB = fracB | 0x0010000000000000ULL;
    }

    int expZ = expA - expB;
    int shift = 55;
    if (sigA < sigB)
    {
        expZ = expZ - 1;
        shift = 56;
    }
    uint64 hi = sigA >> (uint)(64 - shift);
    uint64 lo = sigA << (uint)shift;
    uint64 q = __vmcc_d_div128_by64(hi, lo, sigB);
    if (__vmcc_d_rem != 0ULL) q = q | 1ULL;
    return __vmcc_d_pack(sign, expZ, q);
}

int __vmcc_d_cmp(uint64 a, uint64 b)
{
    if (__vmcc_d_is_nan(a) || __vmcc_d_is_nan(b)) return 2;
    uint64 absA = a & 0x7FFFFFFFFFFFFFFFULL;
    uint64 absB = b & 0x7FFFFFFFFFFFFFFFULL;
    if (absA == 0ULL && absB == 0ULL) return 0;
    int signA = (int)(a >> 63);
    int signB = (int)(b >> 63);
    if (signA != signB)
    {
        if (signA != 0) return -1;
        return 1;
    }
    if (absA == absB) return 0;
    if (signA == 0)
    {
        if (absA < absB) return -1;
        return 1;
    }
    if (absA > absB) return -1;
    return 1;
}

uint64 __vmcc_u64_to_d_sign(uint64 x, int sign)
{
    if (x == 0ULL) return __vmcc_d_sign_bits(sign);
    int msb = 63;
    while (msb > 0 && ((x >> (uint)msb) & 1ULL) == 0ULL) msb = msb - 1;
    uint64 mantExt;
    if (msb > 55) mantExt = __vmcc_d_shr_jam64(x, msb - 55);
    else mantExt = x << (uint)(55 - msb);
    return __vmcc_d_pack(sign, msb, mantExt);
}

uint64 __vmcc_u64_to_d(uint64 x)
{
    return __vmcc_u64_to_d_sign(x, 0);
}

uint64 __vmcc_i64_to_d(long x)
{
    int sign = 0;
    uint64 u = (uint64)x;
    if (x < 0)
    {
        sign = 1;
        u = 0ULL - u;
    }
    return __vmcc_u64_to_d_sign(u, sign);
}

uint64 __vmcc_u32_to_d(uint x)
{
    return __vmcc_u64_to_d((uint64)x);
}

uint64 __vmcc_i32_to_d(int x)
{
    return __vmcc_i64_to_d((long)x);
}

uint64 __vmcc_d_to_u64(uint64 d)
{
    if (__vmcc_d_is_nan(d)) return 0ULL;
    int sign = (int)(d >> 63);
    if (sign != 0) return 0ULL;
    int exp = (int)((d >> 52) & 0x7FFULL);
    uint64 frac = d & 0x000FFFFFFFFFFFFFULL;
    if (exp == 2047) return 0xFFFFFFFFFFFFFFFFULL;
    if (exp == 0)
    {
        if (frac == 0ULL) return 0ULL;
        exp = -1022;
        while (frac < 0x0010000000000000ULL)
        {
            frac = frac << 1;
            exp = exp - 1;
        }
    }
    else
    {
        exp = exp - 1023;
        frac = frac | 0x0010000000000000ULL;
    }
    if (exp < 0) return 0ULL;
    if (exp > 63) return 0xFFFFFFFFFFFFFFFFULL;
    if (exp >= 52) return frac << (uint)(exp - 52);
    return frac >> (uint)(52 - exp);
}

long __vmcc_d_to_i64(uint64 d)
{
    if (__vmcc_d_is_nan(d)) return 0;
    int sign = (int)(d >> 63);
    int exp = (int)((d >> 52) & 0x7FFULL);
    uint64 frac = d & 0x000FFFFFFFFFFFFFULL;
    if (exp == 2047)
    {
        if (sign != 0) return (long)0x8000000000000000ULL;
        return (long)0x7FFFFFFFFFFFFFFFULL;
    }
    if (exp == 0)
    {
        if (frac == 0ULL) return 0;
        exp = -1022;
        while (frac < 0x0010000000000000ULL)
        {
            frac = frac << 1;
            exp = exp - 1;
        }
    }
    else
    {
        exp = exp - 1023;
        frac = frac | 0x0010000000000000ULL;
    }
    if (exp < 0) return 0;
    if (exp > 62)
    {
        if (sign != 0) return (long)0x8000000000000000ULL;
        return (long)0x7FFFFFFFFFFFFFFFULL;
    }
    uint64 v;
    if (exp >= 52) v = frac << (uint)(exp - 52);
    else v = frac >> (uint)(52 - exp);
    if (sign != 0) return (long)(0ULL - v);
    return (long)v;
}

uint __vmcc_d_to_u32(uint64 d)
{
    return (uint)__vmcc_d_to_u64(d);
}

int __vmcc_d_to_i32(uint64 d)
{
    return (int)__vmcc_d_to_i64(d);
}

uint __vmcc_f_pack(int sign, int exp, uint64 mantExt)
{
    uint signBits = 0;
    if (sign != 0) signBits = 0x80000000U;
    if (mantExt == 0ULL) return signBits;
    while (mantExt >= 0x08000000ULL)
    {
        if ((mantExt & 1ULL) != 0ULL) mantExt = (mantExt >> 1) | 1ULL;
        else mantExt = mantExt >> 1;
        exp = exp + 1;
    }
    while (mantExt < 0x04000000ULL && exp > -150)
    {
        mantExt = mantExt << 1;
        exp = exp - 1;
    }
    if (exp < -126)
    {
        mantExt = __vmcc_d_shr_jam64(mantExt, -126 - exp);
        exp = -126;
    }
    uint64 mant = mantExt >> 3;
    uint64 round = mantExt & 7ULL;
    if (round > 4ULL || (round == 4ULL && (mant & 1ULL) != 0ULL)) mant = mant + 1ULL;
    if (mant >= 0x02000000ULL)
    {
        mant = mant >> 1;
        exp = exp + 1;
    }
    if (exp > 127) return signBits | 0x7F800000U;
    if (exp <= -126)
    {
        if (mant >= 0x00800000ULL) return signBits | 0x00800000U;
        return signBits | (uint)(mant & 0x007FFFFFULL);
    }
    return signBits | (((uint)(exp + 127)) << 23) | ((uint)mant & 0x007FFFFFU);
}

uint __vmcc_d_to_f32(uint64 d)
{
    int sign = (int)(d >> 63);
    int exp = (int)((d >> 52) & 0x7FFULL);
    uint64 frac = d & 0x000FFFFFFFFFFFFFULL;
    if (exp == 2047)
    {
        if (frac != 0ULL) return __vmcc_f_pack(sign, 128, 0x06000000ULL);
        if (sign != 0) return 0xFF800000U;
        return 0x7F800000U;
    }
    if (exp == 0)
    {
        if (frac == 0ULL)
        {
            if (sign != 0) return 0x80000000U;
            return 0U;
        }
        exp = -1022;
        while (frac < 0x0010000000000000ULL)
        {
            frac = frac << 1;
            exp = exp - 1;
        }
    }
    else
    {
        exp = exp - 1023;
        frac = frac | 0x0010000000000000ULL;
    }
    return __vmcc_f_pack(sign, exp, __vmcc_d_shr_jam64(frac, 26));
}

uint64 __vmcc_f32_to_d(uint f)
{
    int sign = (int)(f >> 31);
    int exp = (int)((f >> 23) & 255U);
    uint frac = f & 0x007FFFFFU;
    if (exp == 255)
    {
        if (frac != 0U) return __vmcc_d_qnan();
        return __vmcc_d_sign_bits(sign) | 0x7FF0000000000000ULL;
    }
    if (exp == 0)
    {
        if (frac == 0U) return __vmcc_d_sign_bits(sign);
        exp = -126;
        while (frac < 0x00800000U)
        {
            frac = frac << 1;
            exp = exp - 1;
        }
    }
    else
    {
        exp = exp - 127;
        frac = frac | 0x00800000U;
    }
    return __vmcc_d_pack(sign, exp, ((uint64)frac) << 32);
}

)TC";
}

static std::string baseNameNoExt(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string s = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = s.find_last_of('.');
    if (dot != std::string::npos) s = s.substr(0, dot);
    if (s.empty()) s = "vm_program";
    for (char& c : s) {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    return s;
}

static std::vector<uint8_t> buildProgramImage(const std::vector<uint8_t>& bytecode,
                                              const std::string& programName,
                                              uint32_t memoryWords) {
    if (programName.size() >= PROGRAM_NAME_FIELD_BYTES) {
        std::ostringstream ss;
        ss << "program name '" << programName << "' is too long for the header; max "
           << (PROGRAM_NAME_FIELD_BYTES - 1) << " ASCII bytes";
        throw CompileError(ss.str());
    }

    std::vector<uint8_t> image;
    image.reserve(PROGRAM_HEADER_BYTES + bytecode.size());
    image.insert(image.end(), PROGRAM_MAGIC, PROGRAM_MAGIC + 4);
    image.resize(4 + PROGRAM_NAME_FIELD_BYTES, 0u);
    for (size_t i = 0; i < programName.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(programName[i]);
        if (c == 0 || c > 0x7F || std::isspace(c)) {
            throw CompileError("program name must be non-space ASCII");
        }
        image[PROGRAM_NAME_OFFSET + i] = static_cast<uint8_t>(c);
    }
    image[PROGRAM_NAME_OFFSET + programName.size()] = 0u;
    image[PROGRAM_NAME_END_OFFSET] = 0u;

    image.resize(image.size() + PROGRAM_ICON_BYTES, 0u);
    image.push_back(static_cast<uint8_t>((memoryWords >> 24) & 0xFF));
    image.push_back(static_cast<uint8_t>((memoryWords >> 16) & 0xFF));
    image.push_back(static_cast<uint8_t>((memoryWords >> 8) & 0xFF));
    image.push_back(static_cast<uint8_t>(memoryWords & 0xFF));
    image.insert(image.end(), bytecode.begin(), bytecode.end());
    return image;
}

static void usage(const char* argv0) {
    std::cerr << "Usage: " << argv0 << " input.tc -o out.bin [--hex out.hex] [--array out.h] [--array-name vm_program] [--var-base initial_sp] [--stack-words reserve_words] [-O0|-O1|-O2|-O3|--no-opt|--opt-level N] [-DNAME=value] [-I include_dir]\n";
}

#ifndef VMCC_FRONTEND_LIBRARY
int main(int argc, char** argv) {
    try {
        if (argc < 2) { usage(argv[0]); return 1; }
        std::string input;
        std::string outBin;
        std::string outHex;
        std::string outArray;
        std::string arrayName = "vm_program";
        uint32_t stackBase = 1024;
        uint32_t stackReserveWords = 0;
        int optimizationLevel = 3;
        std::unordered_map<std::string, std::string> cliDefines;
        std::vector<std::string> includePaths;

        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            auto needValue = [&](const char* opt) -> std::string {
                if (i + 1 >= argc) throw CompileError(std::string("missing value after ") + opt);
                return argv[++i];
            };
            if (a.rfind("-D", 0) == 0) {
                std::string def;
                if (a.size() == 2) def = needValue("-D");
                else def = a.substr(2);
                size_t eq = def.find('=');
                std::string name = (eq == std::string::npos) ? def : def.substr(0, eq);
                std::string value = (eq == std::string::npos) ? "1" : def.substr(eq + 1);
                if (name.empty() || !ppIsIdentStart(name[0])) throw CompileError("bad -D macro name: " + name);
                for (char ch : name) if (!ppIsIdentChar(ch)) throw CompileError("bad -D macro name: " + name);
                cliDefines[name] = value;
            } else if (a.rfind("-I", 0) == 0) {
                if (a.size() == 2) includePaths.push_back(needValue("-I"));
                else includePaths.push_back(a.substr(2));
            } else if (a == "-o") outBin = needValue("-o");
            else if (a == "--hex") outHex = needValue("--hex");
            else if (a == "--array") outArray = needValue("--array");
            else if (a == "--array-name") arrayName = needValue("--array-name");
            else if (a == "--var-base") {
                unsigned long long v = std::stoull(needValue("--var-base"));
                if (v > std::numeric_limits<int32_t>::max()) throw CompileError("--var-base out of int32 range");
                stackBase = static_cast<uint32_t>(v);
            } else if (a == "--stack-words") {
                unsigned long long v = std::stoull(needValue("--stack-words"));
                if (v > std::numeric_limits<uint32_t>::max()) throw CompileError("--stack-words out of uint32 range");
                stackReserveWords = static_cast<uint32_t>(v);
            } else if (a == "--no-opt" || a == "--no-optimization") {
                optimizationLevel = 0;
            } else if (a == "--opt-level") {
                int v = std::stoi(needValue("--opt-level"));
                if (v < 0 || v > 3) throw CompileError("--opt-level must be between 0 and 3");
                optimizationLevel = v;
            } else if (a.size() == 3 && a[0] == '-' && a[1] == 'O' && a[2] >= '0' && a[2] <= '3') {
                optimizationLevel = a[2] - '0';
            } else if (a == "-h" || a == "--help") { usage(argv[0]); return 0; }
            else if (!a.empty() && a[0] == '-') throw CompileError("unknown option: " + a);
            else if (input.empty()) input = a;
            else throw CompileError("multiple input files given");
        }

        if (input.empty()) throw CompileError("no input file given");
        if (outBin.empty()) outBin = baseNameNoExt(input) + ".bin";
        std::string programName = baseNameNoExt(input);

        std::string source = preprocessSourceFile(input, cliDefines, includePaths);
        Lexer probeLexer(source, input);
        std::vector<Token> toks = probeLexer.lexAll();
        if (tokensNeedSoftDouble(toks)) {
            source += "\n#line 1 \"<vmcc_soft_double>\"\n";
            source += softDoubleSupportSource();
            Lexer lx(source, input);
            toks = lx.lexAll();
        }
        Parser parser(std::move(toks), stackBase, stackReserveWords, optimizationLevel);
        std::vector<uint8_t> bytecode = parser.compile();
        uint32_t memoryWords = parser.requiredMemoryWords();
        std::vector<uint8_t> image = buildProgramImage(bytecode, programName, memoryWords);

        writeBinary(outBin, image);
        if (!outHex.empty()) writeHex(outHex, image);
        if (!outArray.empty()) writeArrayHeader(outArray, image, arrayName);

        std::cout << "compiled " << input << " -> " << outBin
                  << " (" << image.size() << " bytes, " << bytecode.size()
                  << " bytecode bytes, memory " << memoryWords << " words)\n";
        if (!outHex.empty()) std::cout << "hex dump: " << outHex << "\n";
        if (!outArray.empty()) std::cout << "C array: " << outArray << "\n";
        return 0;
    } catch (const CompileError& e) {
        std::cerr << "vmcc error: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
#endif
