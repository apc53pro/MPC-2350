#define VMCC_FRONTEND_LIBRARY
#include "vm_tiny_c_compiler.cpp"

// NARMCC is the native-code sibling of VMCC.  The VMCC translation unit above
// supplies the common preprocessor, lexer, tokens, literal handling and source
// diagnostics.  This file deliberately owns a separate, byte-addressed native
// IR and Thumb-2 backend; it never emits or consumes VM bytecode.

#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <functional>
#include <set>
#include "narm_numeric_ops.h"

namespace narmcc {

static constexpr uint32_t kHeaderBytes = 0x64;
static constexpr uint32_t kMachineArmv8mMainThumb2 = 0x00080001;
static constexpr uint32_t kRequiredFlags = (1u << 0) | (1u << 2) | (1u << 3) | (1u << 4);
static constexpr uint32_t kBackgroundDefaultFlag = 1u << 5;
static constexpr uint32_t kCrcOffset = 0x48;
static constexpr uint16_t kCodeWriteApiMinor = 26;
static constexpr uint32_t kMaxCodeBytes = 4u * 1024u * 1024u;

enum class BaseType { Void, I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Struct, Union };
static bool legacyFloatLiterals = false;
// --preemptive: the target firmware (NARM API 1.20+) preempts programs with
// PendSV, so cooperative safepoint polls are omitted and the image requires
// API 1.20; older cooperative firmware refuses to load it.
static bool preemptiveTarget = false;

struct FunctionSignature;

struct NType {
    BaseType base = BaseType::I32;
    uint8_t pointers = 0;
    std::vector<uint32_t> arrays;
    // True when the outermost pointer points at the array dimensions stored
    // in arrays (for example int (*)[3]).  Keeping this distinction avoids
    // confusing a pointer-to-array with an array-of-pointers.
    bool pointerTargetsArray = false;
    std::shared_ptr<FunctionSignature> function;
    uint8_t bitOffset = 0;
    uint8_t bitWidth = 0;
    std::string tag;
    uint32_t aggregateBytes = 0;
    uint32_t aggregateAlignment = 1;
    bool volatileValue = false;

    bool isVoid() const { return arrays.empty() && pointers == 0 && base == BaseType::Void; }
    bool isPointer() const { return pointers != 0; }
    bool isArray() const { return !arrays.empty() && !pointerTargetsArray; }
    bool isFloat() const { return arrays.empty() && pointers == 0 && (base == BaseType::F32 || base == BaseType::F64); }
    bool isFloat32() const { return arrays.empty() && pointers == 0 && base == BaseType::F32; }
    bool isWide() const { return arrays.empty() && pointers == 0 && (base == BaseType::I64 || base == BaseType::U64 || base == BaseType::F64); }
    bool isUnsigned() const {
        return isPointer() || base == BaseType::U8 || base == BaseType::U16 || base == BaseType::U32 || base == BaseType::U64;
    }

    uint32_t scalarBytes() const {
        if (pointers) return 4;
        switch (base) {
            case BaseType::Void: return 0;
            case BaseType::I8: case BaseType::U8: return 1;
            case BaseType::I16: case BaseType::U16: return 2;
            case BaseType::I32: case BaseType::U32: case BaseType::F32: return 4;
            case BaseType::I64: case BaseType::U64: case BaseType::F64: return 8;
            case BaseType::Struct: case BaseType::Union: return aggregateBytes;
        }
        return 0;
    }

    uint32_t objectBytes() const {
        if (pointerTargetsArray) return 4u;
        uint64_t bytes = scalarBytes();
        for (uint32_t count : arrays) bytes *= count;
        if (bytes > 0xFFFFFFFFu) throw CompileError("native object size exceeds 4 GiB");
        return static_cast<uint32_t>(bytes);
    }

    uint32_t alignment() const {
        if (!pointers && (base == BaseType::Struct || base == BaseType::Union))
            return aggregateAlignment;
        return std::min<uint32_t>(scalarBytes(), 8u);
    }

    NType elementType() const {
        NType result = *this;
        if (result.pointerTargetsArray) {
            if (!result.pointers) throw CompileError("internal error: array-target pointer has no pointer layer");
            --result.pointers;
            result.pointerTargetsArray = false;
        }
        else if (!result.arrays.empty()) result.arrays.erase(result.arrays.begin());
        else if (result.pointers) --result.pointers;
        return result;
    }

    NType decayed() const {
        if (!isArray()) return *this;
        NType result = *this;
        result.arrays.erase(result.arrays.begin());
        ++result.pointers;
        result.pointerTargetsArray = !result.arrays.empty();
        return result;
    }
};

struct FunctionSignature {
    NType returnType;
    std::vector<NType> params;
    bool variadic = false;
};

static bool sameNType(const NType& a, const NType& b) {
    if (a.base != b.base || a.pointers != b.pointers || a.arrays != b.arrays ||
        a.pointerTargetsArray != b.pointerTargetsArray || a.tag != b.tag ||
        a.bitOffset != b.bitOffset || a.bitWidth != b.bitWidth ||
        static_cast<bool>(a.function) != static_cast<bool>(b.function)) return false;
    if (!a.function) return true;
    if (!sameNType(a.function->returnType, b.function->returnType) ||
        a.function->params.size() != b.function->params.size() ||
        a.function->variadic != b.function->variadic) return false;
    for (size_t i = 0; i < a.function->params.size(); ++i)
        if (!sameNType(a.function->params[i], b.function->params[i])) return false;
    return true;
}

struct AggregateField {
    NType type;
    std::string name;
    uint32_t offset = 0;
};

struct AggregateType {
    std::string tag;
    bool isUnion = false;
    uint32_t bytes = 0;
    uint32_t alignment = 1;
    std::vector<AggregateField> fields;
};

struct Expr;
struct Stmt;
using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

enum class ExprKind { Constant, StringLiteral, Variable, Unary, Binary, Conditional, Assign, Call, Index, Member, Cast, IncDec, Sizeof };

struct Expr {
    ExprKind kind = ExprKind::Constant;
    Token where;
    uint64_t value = 0;
    std::string text;
    std::string stringValue;
    NType type;
    bool postfix = false;
    ExprPtr lhs;
    ExprPtr rhs;
    ExprPtr third;
    std::vector<ExprPtr> args;
};

struct AggregateInitializer {
    uint32_t offset = 0;
    NType type;
    ExprPtr value;
};

enum class StmtKind {
    Empty, Block, Declaration, DeclarationList, Expression, If, While, DoWhile, For,
    Switch, Case, Default, Goto, Label, Return, Break, Continue
};

struct Stmt {
    StmtKind kind = StmtKind::Empty;
    Token where;
    std::vector<StmtPtr> statements;
    NType declType;
    std::string name;
    uint32_t frameOffset = 0;
    uint64_t caseValue = 0;
    ExprPtr init;
    std::vector<uint64_t> initValues;
    std::vector<std::string> initSymbols;
    std::vector<AggregateInitializer> aggregateInitializers;
    bool hasAggregateInit = false;
    bool staticStorage = false;
    std::string staticSymbol;
    ExprPtr expr;
    ExprPtr expr2;
    ExprPtr expr3;
    StmtPtr body;
    StmtPtr other;
};

struct Parameter {
    NType type;
    std::string name;
    Token where;
    uint32_t frameOffset = 0;
};

// Where a function or variable lives, as its modifier asks.
enum class Placement : uint8_t { Default, Flash, Psram, Sram, PreferSram, SramRx, PsramRx };

static bool isRxPlacement(Placement placement) {
    return placement == Placement::SramRx || placement == Placement::PsramRx;
}

static Placement placementKeyword(const std::string& text) {
    if (text == "__flash") return Placement::Flash;
    if (text == "__psram") return Placement::Psram;
    if (text == "__sram") return Placement::Sram;
    if (text == "__prefer_sram") return Placement::PreferSram;
    if (text == "__sram_rx") return Placement::SramRx;
    if (text == "__psram_rx") return Placement::PsramRx;
    return Placement::Default;
}

// The data block a global lives in, and the register that holds its base.
enum class Space : uint8_t { Data, Fast, Ro };

struct Function {
    NType returnType;
    std::string name;
    Token where;
    std::vector<Parameter> params;
    bool variadic = false;
    StmtPtr body;
    bool defined = false;
    Placement placement = Placement::Default;
    uint32_t frameBytes = 0;
    uint32_t scratchBase = 0;
    uint32_t scratchSlots = 0;
};

enum class GlobalInitKind { Zero, Integer, Aggregate, DataAddress, ArrayAddress, FunctionAddress };

struct Global {
    NType type;
    std::string name;
    Token where;
    GlobalInitKind initKind = GlobalInitKind::Zero;
    uint64_t initValue = 0;
    std::vector<uint64_t> initValues;
    std::vector<std::string> initSymbols;
    std::string initSymbol;
    uint32_t arenaOffset = 0;
    uint32_t rxSlot = 0;       // DATA word holding the loader-resolved address of an RX array
    bool inBss = true;
    Placement placement = Placement::Default;
    bool isConst = false;      // the object itself is const
    Space space = Space::Data; // set by layoutGlobals
};

struct Program {
    std::vector<Function> functions;
    std::vector<Global> globals;
    std::vector<AggregateType> aggregates;
    std::vector<std::string> stringLiterals;
};

[[noreturn]] static void failAt(const Token& token, const std::string& message) {
    std::ostringstream out;
    if (!token.file.empty()) out << token.file << ':';
    out << token.line << ':' << token.col << ": " << message;
    throw CompileError(out.str());
}

#include "narmcc_constants.inc"

class NativeParser {
public:
    explicit NativeParser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    Program parse() {
        Program program;
        while (!atEnd()) {
            if (is("typedef")) parseTypedef();
            else if (is("enum") && (current(1).text == "{" || current(2).text == "{"))
                parseEnumDefinition();
            else if ((is("struct") || is("union")) && current(1).kind == TokKind::Ident &&
                current(2).text == "{") parseAggregateDefinition();
            else if ((is("struct") || is("union")) && current(1).kind == TokKind::Ident &&
                     current(2).text == ";") parseAggregateForwardDeclaration();
            else parseExternal(program);
        }
        for (Global& global : staticGlobals_) program.globals.push_back(std::move(global));
        for (const auto& entry : aggregates_) program.aggregates.push_back(entry.second);
        program.stringLiterals = stringLiterals_;
        return program;
    }

private:
    std::vector<Token> tokens_;
    size_t pos_ = 0;
    std::unordered_map<std::string, AggregateType> aggregates_;
    std::unordered_map<std::string, NType> typedefs_;
    std::unordered_map<std::string, uint32_t> enumConstants_;
    std::vector<std::string> stringLiterals_;
    std::unordered_map<std::string, uint32_t> stringLiteralIds_;
    std::vector<Global> staticGlobals_;
    std::string currentFunctionName_;
    uint32_t nextStaticLocal_ = 0;
    bool lastPointerConst_ = false;

    const Token& current(size_t lookahead = 0) const {
        size_t index = pos_ + lookahead;
        return index < tokens_.size() ? tokens_[index] : tokens_.back();
    }

    bool atEnd() const { return current().kind == TokKind::End; }
    bool is(const std::string& text) const { return current().text == text; }

    bool match(const std::string& text) {
        if (!is(text)) return false;
        ++pos_;
        return true;
    }

    Token take() {
        Token token = current();
        if (!atEnd()) ++pos_;
        return token;
    }

    Token expect(const std::string& text) {
        if (!is(text)) failAt(current(), "expected '" + text + "', got '" + current().text + "'");
        return take();
    }

    Token expectIdentifier(const char* what) {
        if (current().kind != TokKind::Ident && current().kind != TokKind::Keyword)
            failAt(current(), std::string("expected ") + what);
        return take();
    }

    bool isTypeStart(const Token& token) const {
        return typedefs_.count(token.text) != 0 || token.text == "void" || token.text == "int" || token.text == "uint" ||
               token.text == "int8" || token.text == "uint8" || token.text == "uint8_t" || token.text == "int16" ||
               token.text == "uint16" || token.text == "char" || token.text == "bool" ||
               token.text == "_Bool" || token.text == "float" || token.text == "double" || token.text == "unsigned" ||
               token.text == "signed" || token.text == "short" || token.text == "const" ||
               token.text == "volatile" || token.text == "static" || token.text == "extern" ||
               token.text == "long" || token.text == "struct" || token.text == "union" || token.text == "enum";
    }

    NType parseType(bool includePointerDeclarators = true) {
        bool isVolatile = false;
        while (is("const") || is("volatile") || is("static") || is("extern")) {
            if (is("volatile")) isVolatile = true;
            take();
        }
        NType type;
        auto alias = typedefs_.find(current().text);
        if (alias != typedefs_.end()) {
            type = alias->second;
            take();
        }
        else if (match("void")) type.base = BaseType::Void;
        else if (match("char")) type.base = BaseType::U8;
        else if (match("bool") || match("_Bool")) type.base = BaseType::U8;
        else if (match("int8")) type.base = BaseType::I8;
        else if (match("uint8") || match("uint8_t")) type.base = BaseType::U8;
        else if (match("int16")) type.base = BaseType::I16;
        else if (match("uint16")) type.base = BaseType::U16;
        else if (match("uint")) type.base = BaseType::U32;
        else if (match("long")) { type.base = match("long") ? BaseType::I64 : BaseType::I32; match("int"); }
        else if (match("float")) type.base = BaseType::F32;
        else if (match("double")) type.base = BaseType::F64;
        else if (match("enum")) {
            if (current().kind == TokKind::Ident) take();
            type.base = BaseType::I32;
        }
        else if (is("struct") || is("union")) {
            bool isUnion = match("union");
            if (!isUnion) expect("struct");
            Token tag = expectIdentifier("aggregate tag");
            auto found = aggregates_.find(tag.text);
            if (found == aggregates_.end()) failAt(tag, "unknown aggregate type '" + tag.text + "'");
            if (found->second.isUnion != isUnion)
                failAt(tag, "aggregate kind does not match earlier declaration of '" + tag.text + "'");
            type.base = isUnion ? BaseType::Union : BaseType::Struct;
            type.tag = tag.text;
            type.aggregateBytes = found->second.bytes;
            type.aggregateAlignment = found->second.alignment;
        }
        else if (match("unsigned")) {
            if (match("char")) type.base = BaseType::U8;
            else if (match("short")) { match("int"); type.base = BaseType::U16; }
            else if (match("long")) { type.base = match("long") ? BaseType::U64 : BaseType::U32; match("int"); }
            else { match("int"); type.base = BaseType::U32; }
        } else {
            match("signed");
            if (match("char")) type.base = BaseType::I8;
            else if (match("short")) { match("int"); type.base = BaseType::I16; }
            else if (match("long")) { type.base = match("long") ? BaseType::I64 : BaseType::I32; match("int"); }
            else if (match("int")) type.base = BaseType::I32;
            else failAt(current(), "expected a C scalar type");
        }
        type.volatileValue = type.volatileValue || isVolatile;
        if (includePointerDeclarators) parsePointerPrefix(type);
        return type;
    }

    void parsePointerPrefix(NType& type) {
        while (match("*")) {
            if (type.pointers == 255) failAt(current(), "pointer nesting is too deep");
            ++type.pointers;
            lastPointerConst_ = false;
            while (is("const") || is("volatile")) {
                if (is("volatile")) type.volatileValue = true;
                if (is("const")) lastPointerConst_ = true;
                take();
            }
        }
    }

    // Parses a declarator's pointers and reports whether the declared object
    // itself is const: 'const T x' or 'T * const x', but not 'const T *x'.
    bool parseObjectPointerPrefix(NType& type, bool leadingConst) {
        const uint8_t before = type.pointers;
        parsePointerPrefix(type);
        return type.pointers != before ? lastPointerConst_ : leadingConst;
    }

    // Removes the placement modifier from the qualifiers that lead a
    // declaration, wherever it sits among them, and reports whether 'const'
    // is one of those qualifiers.
    Placement takePlacement(bool& leadingConst) {
        Placement placement = Placement::Default;
        leadingConst = false;
        for (size_t k = 0;;) {
            const Token& token = current(k);
            const Placement found = placementKeyword(token.text);
            if (found != Placement::Default) {
                if (placement != Placement::Default)
                    failAt(token, "use only one placement modifier per declaration");
                placement = found;
                tokens_.erase(tokens_.begin() + static_cast<std::ptrdiff_t>(pos_ + k));
                continue;
            }
            if (token.text == "const") leadingConst = true;
            else if (token.text != "static" && token.text != "extern" && token.text != "volatile") break;
            ++k;
        }
        return placement;
    }

    void checkGlobalPlacement(const Global& global) {
        if (global.placement == Placement::Flash && !global.isConst)
            failAt(global.where, "__flash needs const: flash cannot be written while the program runs");
        if (isRxPlacement(global.placement)) {
            if (!global.type.isArray() || !global.type.objectBytes())
                failAt(global.where, "__sram_rx and __psram_rx require a fixed-size nonempty array");
            if (is("="))
                failAt(global.where, "RX arrays cannot have an initializer, use narm_code_write");
        }
    }

    void parseFunctionSignatureParameters(FunctionSignature& signature) {
        if (match(")")) return;
        if (is("void") && current(1).text == ")") {
            take();
            take();
            return;
        }
        do {
            if (match("...")) {
                signature.variadic = true;
                expect(")");
                return;
            }
            NType parameter = parseType(false);
            parsePointerPrefix(parameter);
            if (current().kind == TokKind::Ident || current().kind == TokKind::Keyword)
                take(); // Optional parameter name inside the pointer signature.
            parseArraySuffix(parameter, true);
            if (parameter.isArray()) parameter = parameter.decayed();
            if (parameter.isVoid()) failAt(current(), "function-pointer parameter cannot have void type");
            signature.params.push_back(std::move(parameter));
        } while (match(","));
        expect(")");
    }

    bool looksLikeFunctionPointerDeclarator() const {
        if (!is("(") || current(1).text != "*") return false;
        size_t lookahead = 2;
        unsigned bracketDepth = 0;
        for (;; ++lookahead) {
            const Token& token = current(lookahead);
            if (token.kind == TokKind::End) return false;
            if (token.text == "[") ++bracketDepth;
            else if (token.text == "]" && bracketDepth) --bracketDepth;
            else if (token.text == ")" && bracketDepth == 0)
                return current(lookahead + 1u).text == "(";
        }
    }

    bool parseFunctionPointerDeclarator(const NType& base, NType& type, Token& name,
                                        bool allowUnspecifiedArray = false,
                                        bool inferUnspecifiedArray = false) {
        if (!looksLikeFunctionPointerDeclarator()) return false;
        expect("(");
        expect("*");
        while (is("const") || is("volatile")) take();
        name = expectIdentifier("function-pointer name");
        type = base;
        ++type.pointers;
        parseArraySuffix(type, allowUnspecifiedArray, inferUnspecifiedArray);
        expect(")");
        expect("(");
        type.function = std::make_shared<FunctionSignature>();
        type.function->returnType = base;
        parseFunctionSignatureParameters(*type.function);
        return true;
    }

    void parseTypedef() {
        Token where = expect("typedef");
        NType base = parseType(false);
        for (;;) {
            NType type = base;
            Token name;
            if (!parseFunctionPointerDeclarator(base, type, name)) {
                parsePointerPrefix(type);
                name = expectIdentifier("typedef name");
                parseArraySuffix(type);
            }
            if (!typedefs_.emplace(name.text, type).second)
                failAt(name, "duplicate typedef name '" + name.text + "'");
            if (!match(",")) break;
        }
        expect(";");
        (void)where;
    }

    void parseEnumDefinition() {
        expect("enum");
        if (current().kind == TokKind::Ident) take();
        expect("{");
        uint32_t nextValue = 0;
        while (!match("}")) {
            Token name = expectIdentifier("enumerator name");
            uint32_t value = nextValue;
            if (match("=")) {
                ExprPtr constant = parseExpression();
                value = evaluateIntegerConstant(constant.get());
            }
            if (!enumConstants_.emplace(name.text, value).second)
                failAt(name, "duplicate enumerator '" + name.text + "'");
            nextValue = value + 1u;
            if (match("}")) break;
            expect(",");
            if (match("}")) break;
        }
        expect(";");
    }

    static uint32_t alignValue(uint32_t value, uint32_t alignment) {
        return (value + alignment - 1u) & ~(alignment - 1u);
    }

    void parseAggregateDefinition() {
        bool isUnion = match("union");
        if (!isUnion) expect("struct");
        Token tag = expectIdentifier("aggregate tag");
        auto existing = aggregates_.find(tag.text);
        if (existing != aggregates_.end() && !existing->second.fields.empty())
            failAt(tag, "duplicate aggregate definition '" + tag.text + "'");
        expect("{");
        AggregateType aggregate;
        aggregate.tag = tag.text;
        aggregate.isUnion = isUnion;
        if (existing != aggregates_.end() && existing->second.isUnion != isUnion)
            failAt(tag, "aggregate kind does not match forward declaration of '" + tag.text + "'");
        aggregates_[tag.text] = aggregate;
        uint32_t nextOffset = 0;
        bool activeBitStorage = false;
        uint32_t bitStorageOffset = 0;
        uint32_t usedBits = 0;
        uint32_t bitStorageBytes = 0;
        while (!match("}")) {
            NType fieldType = parseType(false);
            parsePointerPrefix(fieldType);
            Token fieldName = expectIdentifier("field name");
            parseArraySuffix(fieldType);
            uint32_t bitWidth = 0;
            if (match(":")) {
                ExprPtr width = parseExpression();
                uint64_t requested=evaluateIntegerConstant(width.get());
                if(requested>64u)failAt(width->where,"bit-field width exceeds 64 bits");
                bitWidth=static_cast<uint32_t>(requested);
            }
            expect(";");
            if (fieldType.isVoid()) failAt(fieldName, "aggregate field cannot have void type");
            if (!fieldType.isPointer() && fieldType.scalarBytes() == 0u)
                failAt(fieldName, "field has incomplete aggregate type");
            uint32_t fieldAlignment = fieldType.alignment();
            aggregate.alignment = std::max(aggregate.alignment, fieldAlignment);
            AggregateField field;
            field.type = fieldType;
            field.name = fieldName.text;
            if (bitWidth) {
                if (fieldType.isPointer() || fieldType.isArray() || fieldType.isFloat() ||
                    fieldType.base == BaseType::Struct || fieldType.base == BaseType::Union)
                    failAt(fieldName, "bit-field must have an integer type");
                uint32_t storageBits = fieldType.scalarBytes() * 8u;
                if (bitWidth > storageBits) failAt(fieldName, "bit-field width exceeds its storage type");
                if (isUnion) {
                    field.offset = 0;
                    field.type.bitOffset = 0;
                    nextOffset = std::max(nextOffset, fieldType.objectBytes());
                } else {
                    if (!activeBitStorage || bitStorageBytes != fieldType.scalarBytes() ||
                        usedBits + bitWidth > storageBits) {
                        bitStorageOffset = alignValue(nextOffset, fieldAlignment);
                        nextOffset = bitStorageOffset + fieldType.scalarBytes();
                        usedBits = 0;
                        bitStorageBytes = fieldType.scalarBytes();
                        activeBitStorage = true;
                    }
                    field.offset = bitStorageOffset;
                    field.type.bitOffset = static_cast<uint8_t>(usedBits);
                    usedBits += bitWidth;
                }
                field.type.bitWidth = static_cast<uint8_t>(bitWidth);
            } else {
                activeBitStorage = false;
                field.offset = isUnion ? 0u : alignValue(nextOffset, fieldAlignment);
                if (isUnion) nextOffset = std::max(nextOffset, fieldType.objectBytes());
                else nextOffset = field.offset + fieldType.objectBytes();
            }
            for (const AggregateField& old : aggregate.fields)
                if (old.name == field.name) failAt(fieldName, "duplicate aggregate field '" + field.name + "'");
            aggregate.fields.push_back(std::move(field));
        }
        expect(";");
        aggregate.bytes = alignValue(nextOffset, aggregate.alignment);
        aggregates_[aggregate.tag] = std::move(aggregate);
    }

    void parseAggregateForwardDeclaration() {
        bool isUnion = match("union");
        if (!isUnion) expect("struct");
        Token tag = expectIdentifier("aggregate tag");
        expect(";");
        auto found = aggregates_.find(tag.text);
        if (found != aggregates_.end()) {
            if (found->second.isUnion != isUnion)
                failAt(tag, "aggregate kind does not match earlier declaration of '" + tag.text + "'");
            return;
        }
        AggregateType aggregate;
        aggregate.tag = tag.text;
        aggregate.isUnion = isUnion;
        aggregates_.emplace(tag.text, std::move(aggregate));
    }

    uint64_t evaluateIntegerConstant(const Expr* expression) {
        NarmConstant value;
        if (!narmEvaluateConstant(expression,value) || value.type.isFloat())
            failAt(expression->where,"integer constant expression required");
        return value.bits;
    }

    uint64_t evaluateInitializer(const Expr* expression,const NType& target) {
        NarmConstant value;uint64_t result;
        if (!narmEvaluateConstant(expression,value) ||
            !narmConvertConstant(value.bits,value.type,target,result))
            failAt(expression->where,"invalid constant initializer");
        return result;
    }

    void parseArraySuffix(NType& type, bool allowUnspecified = false, bool inferUnspecified = false) {
        while (match("[")) {
            if (allowUnspecified && match("]")) {
                type.arrays.push_back(inferUnspecified ? 0u : 1u);
                continue;
            }
            ExprPtr bound = parseExpression();
            uint64_t requested=evaluateIntegerConstant(bound.get());
            if(requested>UINT32_MAX)failAt(bound->where,"array bound exceeds the 32-bit address space");
            uint32_t count=static_cast<uint32_t>(requested);
            if (count == 0u) failAt(bound->where, "array bound must be positive");
            expect("]");
            type.arrays.push_back(count);
            (void)type.objectBytes();
        }
    }

    void parseExternal(Program& program) {
        bool leadingConst = false;
        const Placement placement = takePlacement(leadingConst);
        NType baseType = parseType(false);
        NType type = baseType;
        Token name;
        bool objectConst = false;
        bool functionPointer = parseFunctionPointerDeclarator(baseType, type, name, true, true);
        if (!functionPointer) {
            objectConst = parseObjectPointerPrefix(type, leadingConst);
            name = expectIdentifier("declaration name");
        }
        if (!functionPointer && match("(")) {
            if (isRxPlacement(placement))
                failAt(name, "__sram_rx and __psram_rx reserve arrays and cannot qualify a function");
            Function fn;
            fn.returnType = type;
            fn.name = name.text;
            fn.where = name;
            fn.placement = placement;
            parseParameters(fn);
            if (match(";")) {
                mergeFunction(program, std::move(fn));
                return;
            }
            currentFunctionName_ = fn.name;
            fn.body = parseBlock();
            currentFunctionName_.clear();
            fn.defined = true;
            mergeFunction(program, std::move(fn));
            return;
        }
        NType firstType = type;
        if (!functionPointer) parseArraySuffix(firstType, true, true);
        parseGlobalDeclarators(program, baseType, firstType, name, placement, leadingConst, objectConst);
    }

    void parseParameters(Function& fn) {
        if (match(")")) return;
        if (is("void") && current(1).text == ")") {
            take();
            take();
            return;
        }
        do {
            if (match("...")) {
                fn.variadic = true;
                expect(")");
                return;
            }
            Parameter param;
            NType base = parseType(false);
            Token name;
            bool functionPointer = parseFunctionPointerDeclarator(base, param.type, name, true);
            if (!functionPointer) {
                param.type = base;
                parsePointerPrefix(param.type);
                name = expectIdentifier("parameter name");
                parseArraySuffix(param.type, true);
            }
            param.where = name;
            param.name = name.text;
            if (param.type.isArray()) param.type = param.type.decayed();
            if (param.type.isVoid()) failAt(param.where, "parameter cannot have void type");
            fn.params.push_back(std::move(param));
        } while (match(","));
        expect(")");
    }

    void mergeFunction(Program& program, Function fn) {
        for (Function& old : program.functions) {
            if (old.name != fn.name) continue;
            if (!sameNType(old.returnType, fn.returnType) || old.params.size() != fn.params.size() ||
                old.variadic != fn.variadic)
                failAt(fn.where, "conflicting declaration of function '" + fn.name + "'");
            for (size_t i = 0; i < old.params.size(); ++i)
                if (!sameNType(old.params[i].type, fn.params[i].type))
                    failAt(fn.where, "conflicting parameter type for function '" + fn.name + "'");
            if (old.defined && fn.defined) failAt(fn.where, "duplicate definition of function '" + fn.name + "'");
            if (fn.placement == Placement::Default) fn.placement = old.placement;
            else if (old.placement != Placement::Default && old.placement != fn.placement)
                failAt(fn.where, "conflicting placement for function '" + fn.name + "'");
            if (fn.defined) old = std::move(fn);
            else old.placement = fn.placement;
            return;
        }
        program.functions.push_back(std::move(fn));
    }

    void parseGlobalDeclarators(Program& program, const NType& baseType, const NType& firstType,
                                const Token& firstName, Placement placement, bool leadingConst,
                                bool firstConst) {
        Token name = firstName;
        NType declaratorType = firstType;
        bool objectConst = firstConst;
        for (;;) {
            Global global;
            global.type = declaratorType;
            global.name = name.text;
            global.where = name;
            global.placement = placement;
            global.isConst = objectConst;
            checkGlobalPlacement(global);
            if (declaratorType.isVoid()) failAt(name, "global cannot have void type");
            if (match("=")) parseGlobalInitializer(global);
            else if (global.type.isArray() && global.type.arrays.front() == 0u)
                failAt(name, "array with inferred bound requires an initializer");
            for (const Global& old : program.globals)
                if (old.name == global.name) failAt(name, "duplicate global '" + global.name + "'");
            program.globals.push_back(std::move(global));
            if (!match(",")) break;
            declaratorType = baseType;
            objectConst = parseObjectPointerPrefix(declaratorType, leadingConst);
            name = expectIdentifier("global name");
            parseArraySuffix(declaratorType, true, true);
        }
        expect(";");
    }

    static NType scalarArrayElement(NType type) {
        while (type.isArray()) type = type.elementType();
        return type;
    }

    uint64_t parseConstantInitializerValue(const NType& type) {
        ExprPtr constant=parseExpression();
        return evaluateInitializer(constant.get(),type);
    }

    uint32_t parseArrayInitializerValues(const NType& type, std::vector<uint64_t>& values,
                                         const Token& where) {
        if (!type.isArray()) failAt(where, "internal error: expected an array initializer type");
        expect("{");
        NType element = type.elementType();
        NType scalar = scalarArrayElement(element);
        if (scalar.base == BaseType::Struct || scalar.base == BaseType::Union)
            failAt(where, "arrays of aggregate values are not implemented yet");
        uint32_t count = 0;
        size_t start = values.size();
        if (!match("}")) {
            for (;;) {
                if (current().kind == TokKind::Ident && current().text == "__narm_embed") {
                    // From #embed: one element per byte of the file.
                    Token at = take();
                    expect("(");
                    if (current().kind != TokKind::String) failAt(at, "expected a file name in #embed");
                    std::string path = take().stringValue;
                    expect(")");
                    if (element.isArray()) failAt(at, "#embed initializes a one-dimensional array");
                    std::string bytes = readFile(path);
                    if (type.arrays.front() != 0u && count + bytes.size() > type.arrays.front())
                        failAt(at, "#embed file '" + path + "' is larger than the array");
                    for (unsigned char byte : bytes) values.push_back(byte);
                    count += static_cast<uint32_t>(bytes.size());
                    if (match("}")) break;
                    expect(",");
                    if (match("}")) break;
                    continue;
                }
                if (type.arrays.front() != 0u && count >= type.arrays.front())
                    failAt(current(), "too many values in array initializer");
                if (element.isArray()) {
                    if (!is("{"))
                        failAt(current(), "multidimensional array rows require braces");
                    parseArrayInitializerValues(element, values, where);
                } else {
                    values.push_back(parseConstantInitializerValue(element));
                }
                ++count;
                if (match("}")) break;
                expect(",");
                if (match("}")) break;
            }
        }
        if (type.arrays.front() != 0u) {
            uint32_t scalarBytes = scalar.objectBytes();
            uint32_t scalarsPerElement = element.objectBytes() / scalarBytes;
            size_t expected = start + static_cast<size_t>(type.arrays.front()) * scalarsPerElement;
            values.resize(expected, 0u);
        }
        return count;
    }

    void parseGlobalInitializer(Global& global) {
        global.inBss = false;
        if (global.type.function && global.type.isArray()) {
            bool inferred = global.type.arrays.front() == 0u;
            global.initKind = GlobalInitKind::Aggregate;
            expect("{");
            if (!match("}")) {
                do {
                    match("&");
                    global.initSymbols.push_back(expectIdentifier("function name").text);
                } while (match(",") && !is("}"));
                expect("}");
            }
            if (inferred) {
                if (global.initSymbols.empty()) failAt(global.where, "cannot infer an empty array bound");
                global.type.arrays.front() = static_cast<uint32_t>(global.initSymbols.size());
            }
            uint32_t elements = global.type.objectBytes() / 4u;
            if (global.initSymbols.size() > elements)
                failAt(global.where, "too many function pointers in initializer");
            global.initSymbols.resize(elements);
            return;
        }
        if (global.type.isArray()) {
            bool inferred = global.type.arrays.front() == 0u;
            global.initKind = GlobalInitKind::Aggregate;
            if (current().kind == TokKind::String && global.type.elementType().scalarBytes() == 1u) {
                std::string value;
                while (current().kind == TokKind::String) value += take().stringValue;
                value.push_back('\0');
                if (!inferred && value.size() > global.type.objectBytes())
                    failAt(global.where, "string initializer is too long for array '" + global.name + "'");
                for (unsigned char byte : value) global.initValues.push_back(byte);
            } else {
                uint32_t outerCount = parseArrayInitializerValues(global.type, global.initValues, global.where);
                if (inferred) global.type.arrays.front() = outerCount;
            }
            if (inferred) {
                if (global.initValues.empty()) failAt(global.where, "cannot infer an empty array bound");
                if (global.type.arrays.front() == 0u)
                    global.type.arrays.front() = static_cast<uint32_t>(global.initValues.size());
            }
            NType scalar = scalarArrayElement(global.type);
            uint32_t elements = global.type.objectBytes() / scalar.objectBytes();
            if (global.initValues.size() > elements)
                failAt(global.where, "too many values in initializer for array '" + global.name + "'");
            bool allZero = true;
            for (uint64_t value : global.initValues) allZero = allZero && value == 0u;
            if (allZero) {
                global.inBss = true;
                global.initKind = GlobalInitKind::Zero;
            }
            return;
        }
        if (global.type.function) {
            match("&");
            global.initKind = GlobalInitKind::FunctionAddress;
            global.initSymbol = expectIdentifier("function name").text;
            return;
        }
        if (match("&")) {
            Token symbol = expectIdentifier("symbol after '&'");
            global.initKind = GlobalInitKind::DataAddress;
            global.initSymbol = symbol.text;
            if (global.type.isPointer() && match("[")) {
                global.initKind = GlobalInitKind::ArrayAddress;
                global.initValue = evaluateIntegerConstant(parseExpression().get());
                expect("]");
            }
            return;
        }
        ExprPtr constant = parseExpression();
        // Array decay and array + constant. Resolve the element size and
        // section offset after the array and all RAM functions are laid out.
        if (global.type.isPointer()) {
            const bool plus = constant->kind == ExprKind::Binary && constant->text == "+";
            const Expr* base = plus ? constant->lhs.get() : constant.get();
            if (base->kind == ExprKind::Variable) {
                global.initKind = GlobalInitKind::ArrayAddress;
                global.initSymbol = base->text;
                global.initValue = plus ? evaluateIntegerConstant(constant->rhs.get()) : 0u;
                return;
            }
        }
        global.initKind = GlobalInitKind::Integer;
        global.initValue = evaluateInitializer(constant.get(),global.type);
        if (global.initValue == 0u) {
            global.inBss = true;
            global.initKind = GlobalInitKind::Zero;
        }
    }

    void parseLocalArrayInitializer(Stmt& declaration) {
        NType& type = declaration.declType;
        bool inferred = type.arrays.front() == 0u;
        if (type.function) {
            declaration.hasAggregateInit = true;
            expect("{");
            if (!match("}")) {
                do {
                    match("&");
                    declaration.initSymbols.push_back(expectIdentifier("function name").text);
                } while (match(",") && !is("}"));
                expect("}");
            }
            if (inferred) {
                if (declaration.initSymbols.empty())
                    failAt(declaration.where, "cannot infer an empty array bound");
                type.arrays.front() = static_cast<uint32_t>(declaration.initSymbols.size());
            }
            uint32_t elements = type.objectBytes() / 4u;
            if (declaration.initSymbols.size() > elements)
                failAt(declaration.where, "too many function pointers in local initializer");
            declaration.initSymbols.resize(elements);
            return;
        }
        NType element = type.elementType();
        NType scalar = scalarArrayElement(type);
        if (scalar.base == BaseType::Struct || scalar.base == BaseType::Union)
            failAt(declaration.where, "arrays of aggregate values are not implemented yet");
        declaration.hasAggregateInit = true;
        if (current().kind == TokKind::String && element.scalarBytes() == 1u) {
            std::string value;
            while (current().kind == TokKind::String) value += take().stringValue;
            value.push_back('\0');
            if (!inferred && value.size() > type.objectBytes())
                failAt(declaration.where, "string initializer is too long for local array");
            for (unsigned char byte : value) declaration.initValues.push_back(byte);
        } else {
            uint32_t outerCount = parseArrayInitializerValues(type, declaration.initValues, declaration.where);
            if (inferred) type.arrays.front() = outerCount;
        }
        if (inferred) {
            if (declaration.initValues.empty()) failAt(declaration.where, "cannot infer an empty array bound");
            if (type.arrays.front() == 0u)
                type.arrays.front() = static_cast<uint32_t>(declaration.initValues.size());
        }
        uint32_t elements = type.objectBytes() / scalar.objectBytes();
        if (declaration.initValues.size() > elements)
            failAt(declaration.where, "too many values in local array initializer");
        declaration.initValues.resize(elements, 0);
    }

    void parseLocalAggregateInitializer(Stmt& declaration) {
        NType initializerType = declaration.declType;
        if (is("(")) {
            expect("(");
            initializerType = parseType();
            expect(")");
            if (!sameNType(initializerType, declaration.declType))
                failAt(declaration.where, "compound literal type does not match local aggregate type");
        }
        const auto found = aggregates_.find(declaration.declType.tag);
        if (found == aggregates_.end()) failAt(declaration.where, "unknown aggregate initializer type");
        const AggregateType& aggregate = found->second;
        expect("{");
        size_t positional = 0;
        if (!match("}")) {
            for (;;) {
                const AggregateField* field = nullptr;
                if (match(".")) {
                    Token fieldName = expectIdentifier("designated field name");
                    expect("=");
                    for (const AggregateField& candidate : aggregate.fields)
                        if (candidate.name == fieldName.text) { field = &candidate; break; }
                    if (!field) failAt(fieldName, "unknown designated aggregate field '" + fieldName.text + "'");
                    for (size_t i = 0; i < aggregate.fields.size(); ++i)
                        if (&aggregate.fields[i] == field) { positional = i + 1u; break; }
                } else {
                    if (positional >= aggregate.fields.size())
                        failAt(current(), "too many values in aggregate initializer");
                    field = &aggregate.fields[positional++];
                }
                if (field->type.isArray() || field->type.base == BaseType::Struct ||
                    field->type.base == BaseType::Union)
                    failAt(current(), "nested aggregate initializers are not implemented yet");
                AggregateInitializer initializer;
                initializer.offset = field->offset;
                initializer.type = field->type;
                initializer.value = parseExpression();
                declaration.aggregateInitializers.push_back(std::move(initializer));
                if (match("}")) break;
                expect(",");
                if (match("}")) break;
            }
        }
        declaration.hasAggregateInit = true;
    }

    StmtPtr parseBlock() {
        Token where = expect("{");
        auto block = std::make_unique<Stmt>();
        block->kind = StmtKind::Block;
        block->where = where;
        while (!match("}")) {
            if (atEnd()) failAt(current(), "unterminated block");
            block->statements.push_back(parseStatement());
        }
        return block;
    }

    StmtPtr parseStatement() {
        if (is("{")) return parseBlock();
        if (match(";")) return makeStmt(StmtKind::Empty, current());
        if (match("if")) return parseIf();
        if (match("while")) return parseWhile();
        if (match("do")) return parseDoWhile();
        if (match("for")) return parseFor();
        if (match("switch")) return parseSwitch();
        if (match("case")) return parseCase();
        if (match("default")) return parseDefault();
        if (match("goto")) {
            auto stmt = makeStmt(StmtKind::Goto, current());
            stmt->name = expectIdentifier("goto label").text;
            expect(";");
            return stmt;
        }
        if (match("return")) return parseReturn();
        if (match("break")) {
            auto stmt = makeStmt(StmtKind::Break, current());
            expect(";");
            return stmt;
        }
        if (match("continue")) {
            auto stmt = makeStmt(StmtKind::Continue, current());
            expect(";");
            return stmt;
        }
        if (isTypeStart(current()) || placementKeyword(current().text) != Placement::Default)
            return parseDeclaration(true);
        if (current().kind == TokKind::Ident && current(1).text == ":") {
            Token label = take();
            take();
            auto stmt = makeStmt(StmtKind::Label, label);
            stmt->name = label.text;
            stmt->body = parseStatement();
            return stmt;
        }

        auto stmt = makeStmt(StmtKind::Expression, current());
        stmt->expr = parseExpression();
        expect(";");
        return stmt;
    }

    static StmtPtr makeStmt(StmtKind kind, const Token& where) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = kind;
        stmt->where = where;
        return stmt;
    }

    StmtPtr parseDeclaration(bool semicolon) {
        Token where = current();
        bool leadingConst = false;
        const Placement placement = takePlacement(leadingConst);
        bool staticStorage = false;
        bool externStorage = false;
        for (size_t lookahead = 0;; ++lookahead) {
            const std::string& qualifier = current(lookahead).text;
            if (qualifier == "static") staticStorage = true;
            else if (qualifier == "extern") externStorage = true;
            else if (qualifier != "const" && qualifier != "volatile") break;
        }
        if (externStorage)
            failAt(where, "block-scope extern declarations are not supported by NARMCC");
        if (placement != Placement::Default && !staticStorage)
            failAt(where, "a placement modifier needs static storage for a variable");
        NType base = parseType(false);
        auto list = makeStmt(StmtKind::DeclarationList, where);
        for (;;) {
            NType type = base;
            Token name;
            bool objectConst = false;
            if (parseFunctionPointerDeclarator(base, type, name, true, true)) {
                // Fully parsed above.
            } else if (match("(")) {
                uint8_t beforePointers = type.pointers;
                parsePointerPrefix(type);
                if (type.pointers != static_cast<uint8_t>(beforePointers + 1u))
                    failAt(current(), "NARMCC currently supports one pointer layer in a pointer-to-array declarator");
                name = expectIdentifier("local name");
                expect(")");
                parseArraySuffix(type);
                if (type.arrays.empty())
                    failAt(name, "parenthesized pointer declarator requires an array suffix");
                type.pointerTargetsArray = true;
            } else {
                objectConst = parseObjectPointerPrefix(type, leadingConst);
                name = expectIdentifier("local name");
                parseArraySuffix(type, true, true);
            }
            auto decl = makeStmt(StmtKind::Declaration, name);
            decl->declType = type;
            decl->name = name.text;
            decl->staticStorage = staticStorage;
            if (type.isVoid()) failAt(name, "local cannot have void type");
            if (staticStorage) {
                Global global;
                global.type = type;
                global.where = name;
                global.placement = placement;
                global.isConst = objectConst;
                checkGlobalPlacement(global);
                global.name = ".static." + currentFunctionName_ + '.' + name.text + '.' +
                              std::to_string(nextStaticLocal_++);
                if (match("=")) parseGlobalInitializer(global);
                else if (type.isArray() && type.arrays.front() == 0u)
                    failAt(name, "array with inferred bound requires an initializer");
                decl->declType = global.type;
                decl->staticSymbol = global.name;
                staticGlobals_.push_back(std::move(global));
            } else {
                if (match("=")) {
                    if (type.isArray()) parseLocalArrayInitializer(*decl);
                    else if ((type.base == BaseType::Struct || type.base == BaseType::Union) &&
                             (is("{") || (is("(") && isTypeStart(current(1)))))
                        parseLocalAggregateInitializer(*decl);
                    else decl->init = parseExpression();
                } else if (type.isArray() && type.arrays.front() == 0u)
                    failAt(name, "array with inferred bound requires an initializer");
            }
            list->statements.push_back(std::move(decl));
            if (!match(",")) break;
        }
        if (semicolon) expect(";");
        if (list->statements.size() == 1u) {
            StmtPtr only = std::move(list->statements.front());
            return only;
        }
        return list;
    }

    StmtPtr parseIf() {
        auto stmt = makeStmt(StmtKind::If, current());
        expect("(");
        stmt->expr = parseExpression();
        expect(")");
        stmt->body = parseStatement();
        if (match("else")) stmt->other = parseStatement();
        return stmt;
    }

    StmtPtr parseWhile() {
        auto stmt = makeStmt(StmtKind::While, current());
        expect("(");
        stmt->expr = parseExpression();
        expect(")");
        stmt->body = parseStatement();
        return stmt;
    }

    StmtPtr parseDoWhile() {
        auto stmt = makeStmt(StmtKind::DoWhile, current());
        stmt->body = parseStatement();
        expect("while");
        expect("(");
        stmt->expr = parseExpression();
        expect(")");
        expect(";");
        return stmt;
    }

    StmtPtr parseFor() {
        auto stmt = makeStmt(StmtKind::For, current());
        expect("(");
        if (!is(";")) {
            if (isTypeStart(current()) || placementKeyword(current().text) != Placement::Default)
                stmt->other = parseDeclaration(false);
            else stmt->expr = parseExpression();
        }
        expect(";");
        if (!is(";")) stmt->expr2 = parseExpression();
        expect(";");
        if (!is(")")) stmt->expr3 = parseExpression();
        expect(")");
        stmt->body = parseStatement();
        return stmt;
    }

    StmtPtr parseReturn() {
        auto stmt = makeStmt(StmtKind::Return, current());
        if (!is(";")) stmt->expr = parseExpression();
        expect(";");
        return stmt;
    }

    StmtPtr parseSwitch() {
        auto stmt = makeStmt(StmtKind::Switch, current());
        expect("(");
        stmt->expr = parseExpression();
        expect(")");
        stmt->body = parseStatement();
        return stmt;
    }

    uint64_t parseCaseConstant() {
        ExprPtr constant = parseExpression();
        NarmConstant value;uint64_t result;
        if(!narmEvaluateConstant(constant.get(),value)||value.type.isFloat()||
           !narmConvertConstant(value.bits,value.type,{value.type.isUnsigned()?BaseType::U64:BaseType::I64,0},result))
            failAt(constant->where,"integer case constant required");
        return result;
    }

    StmtPtr parseCase() {
        auto stmt = makeStmt(StmtKind::Case, current());
        stmt->caseValue = parseCaseConstant();
        expect(":");
        stmt->body = parseStatement();
        return stmt;
    }

    StmtPtr parseDefault() {
        auto stmt = makeStmt(StmtKind::Default, current());
        expect(":");
        stmt->body = parseStatement();
        return stmt;
    }

    ExprPtr parseExpression() { return parseAssignment(); }

    ExprPtr parseAssignment() {
        ExprPtr lhs = parseConditional();
        static const std::unordered_set<std::string> assignmentOps = {
            "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="
        };
        if (assignmentOps.count(current().text)) {
            Token op = take();
            auto expr = makeExpr(ExprKind::Assign, op);
            expr->text = op.text;
            expr->lhs = std::move(lhs);
            expr->rhs = parseAssignment();
            return expr;
        }
        return lhs;
    }

    ExprPtr parseConditional() {
        ExprPtr condition = parseLogicalOr();
        if (!match("?")) return condition;
        auto expression = makeExpr(ExprKind::Conditional, condition->where);
        expression->lhs = std::move(condition);
        expression->rhs = parseExpression();
        expect(":");
        expression->third = parseConditional();
        return expression;
    }

    ExprPtr parseLogicalOr() { return parseBinary(&NativeParser::parseLogicalAnd, {"||"}); }
    ExprPtr parseLogicalAnd() { return parseBinary(&NativeParser::parseBitwiseOr, {"&&"}); }
    ExprPtr parseBitwiseOr() { return parseBinary(&NativeParser::parseBitwiseXor, {"|"}); }
    ExprPtr parseBitwiseXor() { return parseBinary(&NativeParser::parseBitwiseAnd, {"^"}); }
    ExprPtr parseBitwiseAnd() { return parseBinary(&NativeParser::parseEquality, {"&"}); }
    ExprPtr parseEquality() { return parseBinary(&NativeParser::parseRelational, {"==", "!="}); }
    ExprPtr parseRelational() { return parseBinary(&NativeParser::parseShift, {"<", ">", "<=", ">="}); }
    ExprPtr parseShift() { return parseBinary(&NativeParser::parseAdditive, {"<<", ">>"}); }
    ExprPtr parseAdditive() { return parseBinary(&NativeParser::parseMultiplicative, {"+", "-"}); }
    ExprPtr parseMultiplicative() { return parseBinary(&NativeParser::parseUnary, {"*", "/", "%"}); }

    using ParseMember = ExprPtr (NativeParser::*)();

    ExprPtr parseBinary(ParseMember next, std::initializer_list<const char*> ops) {
        ExprPtr lhs = (this->*next)();
        for (;;) {
            std::string op;
            for (const char* candidate : ops) if (is(candidate)) { op = candidate; break; }
            if (op.empty()) break;
            Token where = take();
            auto expr = makeExpr(ExprKind::Binary, where);
            expr->text = op;
            expr->lhs = std::move(lhs);
            expr->rhs = (this->*next)();
            lhs = std::move(expr);
        }
        return lhs;
    }

    ExprPtr parseUnary() {
        if (is("sizeof")) {
            Token where = take();
            if (match("(")) {
                if (isTypeStart(current())) {
                    NType type = parseType();
                    expect(")");
                    auto expr = makeExpr(ExprKind::Constant, where);
                    expr->value = type.objectBytes();
                    expr->type = {BaseType::U32, 0};
                    return expr;
                }
                auto expr = makeExpr(ExprKind::Sizeof, where);
                expr->lhs = parseExpression();
                expect(")");
                return expr;
            }
            auto expr = makeExpr(ExprKind::Sizeof, where);
            expr->lhs = parseUnary();
            return expr;
        }
        if (is("(") && isTypeStart(current(1))) {
            Token where = take();
            NType type = parseType();
            expect(")");
            auto expr = makeExpr(ExprKind::Cast, where);
            expr->type = type;
            expr->lhs = parseUnary();
            return expr;
        }
        if (is("++") || is("--")) {
            Token op = take();
            auto expr = makeExpr(ExprKind::IncDec, op);
            expr->text = op.text;
            expr->lhs = parseUnary();
            return expr;
        }
        if (is("+") || is("-") || is("!") || is("~") || is("&") || is("*")) {
            Token op = take();
            auto expr = makeExpr(ExprKind::Unary, op);
            expr->text = op.text;
            expr->lhs = parseUnary();
            return expr;
        }
        return parsePostfix();
    }

    ExprPtr parsePostfix() {
        ExprPtr expr = parsePrimary();
        for (;;) {
            if (match("(")) {
                auto call = makeExpr(ExprKind::Call, expr->where);
                if (expr->kind == ExprKind::Variable) call->text = expr->text;
                call->lhs = std::move(expr);
                if (!match(")")) {
                    do { call->args.push_back(parseExpression()); } while (match(","));
                    expect(")");
                }
                expr = std::move(call);
                continue;
            }
            if (match("[")) {
                auto index = makeExpr(ExprKind::Index, expr->where);
                index->lhs = std::move(expr);
                index->rhs = parseExpression();
                expect("]");
                expr = std::move(index);
                continue;
            }
            if (is(".") || is("->")) {
                Token op = take();
                Token field = expectIdentifier("member name");
                auto member = makeExpr(ExprKind::Member, op);
                member->text = field.text;
                member->postfix = op.text == "->";
                member->lhs = std::move(expr);
                expr = std::move(member);
                continue;
            }
            if (is("++") || is("--")) {
                Token op = take();
                auto update = makeExpr(ExprKind::IncDec, op);
                update->text = op.text;
                update->postfix = true;
                update->lhs = std::move(expr);
                expr = std::move(update);
                continue;
            }
            break;
        }
        return expr;
    }

    ExprPtr parsePrimary() {
        Token token = current();
        if (token.kind == TokKind::Number) {
            take();
            auto expr=makeExpr(ExprKind::Constant,token);
            if (token.numKind==NumKind::Double && (!legacyFloatLiterals || token.longDouble)) {
                expr->value=token.u64value;expr->type={BaseType::F64,0};
            } else if (token.numKind==NumKind::Float || token.numKind==NumKind::Double) {
                float value=token.numKind==NumKind::Float?token.fvalue:(float)token.dvalue;
                uint32_t bits;std::memcpy(&bits,&value,4);
                expr->value=bits;expr->type={BaseType::F32,0};
            } else {
                expr->value=token.u64value;
                expr->type={token.literalBits>32?
                    (token.literalUnsigned?BaseType::U64:BaseType::I64):
                    (token.literalUnsigned?BaseType::U32:BaseType::I32),0};
            }
            return expr;
        }
        if (token.kind == TokKind::String) {
            take();
            auto expr = makeExpr(ExprKind::StringLiteral, token);
            expr->stringValue = token.stringValue;
            while (current().kind == TokKind::String) expr->stringValue += take().stringValue;
            auto found = stringLiteralIds_.find(expr->stringValue);
            if (found == stringLiteralIds_.end()) {
                expr->value = static_cast<uint32_t>(stringLiterals_.size());
                stringLiteralIds_.emplace(expr->stringValue, expr->value);
                stringLiterals_.push_back(expr->stringValue);
            } else expr->value = found->second;
            expr->type = {BaseType::U8, 0};
            expr->type.arrays.push_back(static_cast<uint32_t>(expr->stringValue.size()) + 1u);
            return expr;
        }
        if (token.kind == TokKind::Ident || token.kind == TokKind::Keyword) {
            take();
            if (token.text == "true" || token.text == "false") {
                auto expr = makeExpr(ExprKind::Constant, token);
                expr->value = token.text == "true" ? 1u : 0u;
                expr->type = {BaseType::U8, 0};
                return expr;
            }
            auto enumValue = enumConstants_.find(token.text);
            if (enumValue != enumConstants_.end()) {
                auto expr = makeExpr(ExprKind::Constant, token);
                expr->value = enumValue->second;
                expr->type = {BaseType::I32, 0};
                return expr;
            }
            auto expr = makeExpr(ExprKind::Variable, token);
            expr->text = token.text;
            return expr;
        }
        if (match("(")) {
            ExprPtr expr = parseExpression();
            expect(")");
            return expr;
        }
        failAt(token, "expected expression");
    }

    static ExprPtr makeExpr(ExprKind kind, const Token& where) {
        auto expr = std::make_unique<Expr>();
        expr->kind = kind;
        expr->where = where;
        return expr;
    }
};

// A deliberately target-independent optimization layer between parsing and
// Thumb lowering.  The pass order follows the useful small-compiler subset of
// GCC's GENERIC/GIMPLE pipeline: canonicalize and fold expressions first,
// simplify control flow second, then repeat to a fixed point.  Keeping these
// transformations above instruction selection makes them independently
// testable and prevents target peepholes from changing C evaluation order.
class NativeOptimizer {
public:
    NativeOptimizer(Program& program, unsigned level)
        : program_(program), level_(level) {}

    void run() {
        if (level_ == 0) return;
        struct StrictScope {
            bool saved = narmStrictConditionals;
            StrictScope() { narmStrictConditionals = true; }
            ~StrictScope() { narmStrictConditionals = saved; }
        } strict;
        for (unsigned iteration = 0; iteration < (level_ >= 2 ? 4u : 1u); ++iteration) {
            changed_ = false;
            for (Function& function : program_.functions) {
                if (!function.defined) continue;
                if (level_ >= 2) propagateConstants(function.body);
                optimizeStatement(function.body);
            }
            if (!changed_) break;
        }
        if (level_ >= 3) eliminateUnreachableFunctions();
    }

private:
    Program& program_;
    unsigned level_ = 0;
    bool changed_ = false;

    static bool isConstant(const ExprPtr& expression) {
        return expression && expression->kind == ExprKind::Constant;
    }

    static bool isFloatConstant(const ExprPtr& expression) {
        return isConstant(expression) && expression->type.isFloat();
    }

    static float constantFloat(const ExprPtr& expression) {
        float value;
        uint32_t bits = expression->value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    static uint32_t floatBits(float value) {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    static bool truthValue(const ExprPtr& expression) {
        return narmConstantTruth({expression->value,expression->type});
    }

    static bool hasSideEffects(const Expr* expression) {
        if (!expression) return false;
        if (expression->kind == ExprKind::Assign ||
            expression->kind == ExprKind::IncDec ||
            expression->kind == ExprKind::Call) return true;
        if (hasSideEffects(expression->lhs.get()) ||
            hasSideEffects(expression->rhs.get()) ||
            hasSideEffects(expression->third.get())) return true;
        for (const ExprPtr& argument : expression->args)
            if (hasSideEffects(argument.get())) return true;
        return false;
    }

    static ExprPtr cloneConstant(const Expr& source) {
        auto result = std::make_unique<Expr>();
        result->kind = ExprKind::Constant;
        result->where = source.where;
        result->value = source.value;
        result->type = source.type;
        return result;
    }

    static ExprPtr convertConstant(const Expr& source,const NType& target) {
        uint64_t value;
        if(!narmConvertConstant(source.value,source.type,target,value))return nullptr;
        auto result=cloneConstant(source);result->value=value;result->type=target;
        return result;
    }

    using ConstantMap = std::unordered_map<std::string, ExprPtr>;

    void propagateExpression(ExprPtr& expression, ConstantMap& constants,
                             bool lvalue = false) {
        if (!expression) return;
        if (expression->kind == ExprKind::Variable) {
            if (!lvalue) {
                auto found = constants.find(expression->text);
                if (found != constants.end()) {
                    expression = cloneConstant(*found->second);
                    changed_ = true;
                }
            }
            return;
        }
        if (expression->kind == ExprKind::Unary && expression->text == "&") {
            if (expression->lhs && expression->lhs->kind == ExprKind::Variable)
                constants.erase(expression->lhs->text);
            else
                constants.clear();
            propagateExpression(expression->lhs, constants, true);
            return;
        }
        if (expression->kind == ExprKind::Assign) {
            propagateExpression(expression->rhs, constants);
            optimizeExpression(expression->rhs);
            propagateExpression(expression->lhs, constants, true);
            if (expression->lhs && expression->lhs->kind == ExprKind::Variable) {
                const std::string name = expression->lhs->text;
                auto known = constants.find(name);
                if (known != constants.end() &&
                    (expression->text == "=" || expression->text.empty()) &&
                    isConstant(expression->rhs)) {
                    ExprPtr converted = convertConstant(*expression->rhs,
                                                        known->second->type);
                    if (converted) constants[name] = std::move(converted);
                    else constants.erase(name);
                } else {
                    constants.erase(name);
                }
            } else {
                constants.clear();
            }
            return;
        }
        if (expression->kind == ExprKind::IncDec) {
            propagateExpression(expression->lhs, constants, true);
            if (expression->lhs && expression->lhs->kind == ExprKind::Variable)
                constants.erase(expression->lhs->text);
            else
                constants.clear();
            return;
        }
        if (expression->kind == ExprKind::Call) {
            propagateExpression(expression->lhs, constants);
            for (ExprPtr& argument : expression->args)
                propagateExpression(argument, constants);
            // A pointer argument or global side effect can invalidate values
            // not represented in this lightweight non-SSA environment.
            constants.clear();
            return;
        }
        propagateExpression(expression->lhs, constants);
        propagateExpression(expression->rhs, constants);
        propagateExpression(expression->third, constants);
        for (ExprPtr& argument : expression->args)
            propagateExpression(argument, constants);
    }

    void propagateConstants(StmtPtr& statement) {
        if (!statement) return;
        if (statement->kind == StmtKind::Block ||
            statement->kind == StmtKind::DeclarationList) {
            ConstantMap constants;
            for (StmtPtr& child : statement->statements) {
                if (!child) continue;
                if (child->kind == StmtKind::Declaration) {
                    propagateExpression(child->init, constants);
                    optimizeExpression(child->init);
                    // Pointer constants are not propagated: a folded `ptr+n`
                    // would otherwise lose the element-size scaling.
                    if (!child->staticStorage && !child->declType.volatileValue && !child->declType.isArray() &&
                        !child->declType.isPointer() &&
                        child->declType.base != BaseType::Struct &&
                        child->declType.base != BaseType::Union &&
                        isConstant(child->init)) {
                        ExprPtr converted = convertConstant(*child->init,
                                                            child->declType);
                        if (converted) constants[child->name] = std::move(converted);
                        else constants.erase(child->name);
                    } else {
                        constants.erase(child->name);
                    }
                    for (AggregateInitializer& init : child->aggregateInitializers)
                        propagateExpression(init.value, constants);
                    continue;
                }
                if (child->kind == StmtKind::Expression) {
                    propagateExpression(child->expr, constants);
                    optimizeExpression(child->expr);
                    continue;
                }
                if (child->kind == StmtKind::Return) {
                    propagateExpression(child->expr, constants);
                    optimizeExpression(child->expr);
                    constants.clear();
                    continue;
                }
                if (child->kind == StmtKind::If) {
                    propagateExpression(child->expr, constants);
                    optimizeExpression(child->expr);
                    propagateConstants(child->body);
                    propagateConstants(child->other);
                    constants.clear();
                    continue;
                }
                propagateConstants(child);
                constants.clear();
            }
            if (statement->kind == StmtKind::Block)
                removeUnusedDeclarations(*statement);
            return;
        }
        propagateConstants(statement->body);
        propagateConstants(statement->other);
        for (StmtPtr& child : statement->statements) propagateConstants(child);
    }

    static void collectFunctionReferences(
        const Expr* expression,
        const std::unordered_set<std::string>& functionNames,
        std::unordered_set<std::string>& references) {
        if (!expression) return;
        if ((expression->kind == ExprKind::Variable ||
             expression->kind == ExprKind::Call) &&
            functionNames.count(expression->text))
            references.insert(expression->text);
        collectFunctionReferences(expression->lhs.get(), functionNames, references);
        collectFunctionReferences(expression->rhs.get(), functionNames, references);
        collectFunctionReferences(expression->third.get(), functionNames, references);
        for (const ExprPtr& argument : expression->args)
            collectFunctionReferences(argument.get(), functionNames, references);
    }

    static bool containsVariable(const Expr* expression,
                                 const std::string& name) {
        if (!expression) return false;
        if (expression->kind == ExprKind::Variable && expression->text == name)
            return true;
        if (containsVariable(expression->lhs.get(), name) ||
            containsVariable(expression->rhs.get(), name) ||
            containsVariable(expression->third.get(), name)) return true;
        for (const ExprPtr& argument : expression->args)
            if (containsVariable(argument.get(), name)) return true;
        return false;
    }

    static bool containsVariable(const Stmt* statement,
                                 const std::string& name) {
        if (!statement) return false;
        if (containsVariable(statement->init.get(), name) ||
            containsVariable(statement->expr.get(), name) ||
            containsVariable(statement->expr2.get(), name) ||
            containsVariable(statement->expr3.get(), name)) return true;
        for (const AggregateInitializer& init : statement->aggregateInitializers)
            if (containsVariable(init.value.get(), name)) return true;
        for (const StmtPtr& child : statement->statements)
            if (containsVariable(child.get(), name)) return true;
        return containsVariable(statement->body.get(), name) ||
               containsVariable(statement->other.get(), name);
    }

    static bool containsUnstructuredControl(const Stmt* statement) {
        if (!statement) return false;
        if (statement->kind == StmtKind::Goto || statement->kind == StmtKind::Label)
            return true;
        for (const StmtPtr& child : statement->statements)
            if (containsUnstructuredControl(child.get())) return true;
        return containsUnstructuredControl(statement->body.get()) ||
               containsUnstructuredControl(statement->other.get());
    }

    static bool declarationInitializerHasSideEffects(const Stmt& declaration) {
        if (hasSideEffects(declaration.init.get())) return true;
        for (const AggregateInitializer& init : declaration.aggregateInitializers)
            if (hasSideEffects(init.value.get())) return true;
        return false;
    }

    void removeUnusedDeclarations(Stmt& block) {
        if (containsUnstructuredControl(&block)) return;
        for (size_t index = 0; index < block.statements.size(); ++index) {
            StmtPtr& candidate = block.statements[index];
            if (!candidate || candidate->kind != StmtKind::Declaration ||
                candidate->staticStorage || candidate->declType.volatileValue ||
                declarationInitializerHasSideEffects(*candidate)) continue;
            bool used = false;
            for (size_t later = index + 1; later < block.statements.size(); ++later) {
                if (containsVariable(block.statements[later].get(), candidate->name)) {
                    used = true;
                    break;
                }
            }
            if (!used) {
                candidate = makeEmpty(candidate->where);
                changed_ = true;
            }
        }
    }

    static void collectFunctionReferences(
        const Stmt* statement,
        const std::unordered_set<std::string>& functionNames,
        std::unordered_set<std::string>& references) {
        if (!statement) return;
        collectFunctionReferences(statement->init.get(), functionNames, references);
        collectFunctionReferences(statement->expr.get(), functionNames, references);
        collectFunctionReferences(statement->expr2.get(), functionNames, references);
        collectFunctionReferences(statement->expr3.get(), functionNames, references);
        for (const AggregateInitializer& init : statement->aggregateInitializers)
            collectFunctionReferences(init.value.get(), functionNames, references);
        for (const std::string& symbol : statement->initSymbols)
            if (functionNames.count(symbol)) references.insert(symbol);
        for (const StmtPtr& child : statement->statements)
            collectFunctionReferences(child.get(), functionNames, references);
        collectFunctionReferences(statement->body.get(), functionNames, references);
        collectFunctionReferences(statement->other.get(), functionNames, references);
    }

    void eliminateUnreachableFunctions() {
        std::unordered_set<std::string> functionNames;
        for (const Function& function : program_.functions)
            if (function.defined) functionNames.insert(function.name);

        std::unordered_map<std::string, const Function*> definitions;
        for (const Function& function : program_.functions)
            if (function.defined) definitions[function.name] = &function;

        std::unordered_set<std::string> reachable{"main"};
        for (const Global& global : program_.globals) {
            if (!global.initSymbol.empty() && functionNames.count(global.initSymbol))
                reachable.insert(global.initSymbol);
            for (const std::string& symbol : global.initSymbols)
                if (functionNames.count(symbol)) reachable.insert(symbol);
        }

        std::vector<std::string> work(reachable.begin(), reachable.end());
        for (size_t cursor = 0; cursor < work.size(); ++cursor) {
            auto found = definitions.find(work[cursor]);
            if (found == definitions.end()) continue;
            std::unordered_set<std::string> references;
            collectFunctionReferences(found->second->body.get(), functionNames, references);
            for (const std::string& name : references)
                if (reachable.insert(name).second) work.push_back(name);
        }

        const size_t oldSize = program_.functions.size();
        program_.functions.erase(
            std::remove_if(program_.functions.begin(), program_.functions.end(),
                           [&](const Function& function) {
                               return function.defined && !reachable.count(function.name);
                           }),
            program_.functions.end());
        if (program_.functions.size() != oldSize) changed_ = true;
    }

    static NType integerResultType(const ExprPtr& lhs, const ExprPtr& rhs) {
        if (lhs->type.base == BaseType::U32 || rhs->type.base == BaseType::U32)
            return {BaseType::U32, 0};
        return {BaseType::I32, 0};
    }

    void replaceWithConstant(ExprPtr& expression, uint64_t value,
                             const NType& type) {
        Token where = expression->where;
        expression = std::make_unique<Expr>();
        expression->kind = ExprKind::Constant;
        expression->where = where;
        expression->value = value;
        expression->type = type;
        changed_ = true;
    }

    void replaceWithChild(ExprPtr& expression, ExprPtr& child) {
        expression = std::move(child);
        changed_ = true;
    }

    bool foldUnary(ExprPtr& expression) {
        if (!isConstant(expression->lhs)) return false;
        const std::string op = expression->text;
        if (op == "+") {
            replaceWithChild(expression, expression->lhs);
            return true;
        }
        if (op == "!") {
            replaceWithConstant(expression, truthValue(expression->lhs) ? 0u : 1u,
                                {BaseType::I32, 0});
            return true;
        }
        if (isFloatConstant(expression->lhs)) {
            if (op != "-") return false;
            replaceWithConstant(expression, floatBits(-constantFloat(expression->lhs)),
                                {BaseType::F32, 0});
            return true;
        }
        if (op == "-") {
            replaceWithConstant(expression, 0u - expression->lhs->value,
                                expression->lhs->type);
            return true;
        }
        if (op == "~") {
            replaceWithConstant(expression, ~expression->lhs->value,
                                expression->lhs->type);
            return true;
        }
        return false;
    }

    bool foldBinary(ExprPtr& expression) {
        if (!isConstant(expression->lhs) || !isConstant(expression->rhs)) return false;
        const std::string op = expression->text;
        const bool floating = isFloatConstant(expression->lhs) ||
                              isFloatConstant(expression->rhs);
        if (floating) {
            float lhs = isFloatConstant(expression->lhs)
                          ? constantFloat(expression->lhs)
                          : (expression->lhs->type.isUnsigned()
                               ? (float)expression->lhs->value
                               : (float)(int32_t)expression->lhs->value);
            float rhs = isFloatConstant(expression->rhs)
                          ? constantFloat(expression->rhs)
                          : (expression->rhs->type.isUnsigned()
                               ? (float)expression->rhs->value
                               : (float)(int32_t)expression->rhs->value);
            if (op == "+") replaceWithConstant(expression, floatBits(lhs + rhs), {BaseType::F32, 0});
            else if (op == "-") replaceWithConstant(expression, floatBits(lhs - rhs), {BaseType::F32, 0});
            else if (op == "*") replaceWithConstant(expression, floatBits(lhs * rhs), {BaseType::F32, 0});
            else if (op == "/") {
                if (rhs == 0.0f) return false;
                replaceWithConstant(expression, floatBits(lhs / rhs), {BaseType::F32, 0});
            }
            else if (op == "==") replaceWithConstant(expression, lhs == rhs, {BaseType::I32, 0});
            else if (op == "!=") replaceWithConstant(expression, lhs != rhs, {BaseType::I32, 0});
            else if (op == "<") replaceWithConstant(expression, lhs < rhs, {BaseType::I32, 0});
            else if (op == ">") replaceWithConstant(expression, lhs > rhs, {BaseType::I32, 0});
            else if (op == "<=") replaceWithConstant(expression, lhs <= rhs, {BaseType::I32, 0});
            else if (op == ">=") replaceWithConstant(expression, lhs >= rhs, {BaseType::I32, 0});
            else return false;
            return true;
        }

        const uint32_t lhs = expression->lhs->value;
        const uint32_t rhs = expression->rhs->value;
        const bool unsignedMath = expression->lhs->type.isUnsigned() ||
                                  expression->rhs->type.isUnsigned();
        const NType arithmetic = integerResultType(expression->lhs, expression->rhs);
        uint32_t result = 0;
        if (op == "+") result = lhs + rhs;
        else if (op == "-") result = lhs - rhs;
        else if (op == "*") result = lhs * rhs;
        else if (op == "/") {
            if (rhs == 0u || (!unsignedMath && lhs == 0x80000000u && rhs == 0xffffffffu)) return false;
            result = unsignedMath ? lhs / rhs
                                  : (uint32_t)((int32_t)lhs / (int32_t)rhs);
        } else if (op == "%") {
            if (rhs == 0u || (!unsignedMath && lhs == 0x80000000u && rhs == 0xffffffffu)) return false;
            result = unsignedMath ? lhs % rhs
                                  : (uint32_t)((int32_t)lhs % (int32_t)rhs);
        } else if (op == "&") result = lhs & rhs;
        else if (op == "|") result = lhs | rhs;
        else if (op == "^") result = lhs ^ rhs;
        else if (op == "<<") { if (rhs >= 32u) return false; result = lhs << rhs; }
        else if (op == ">>") {
            if (rhs >= 32u) return false;
            result = unsignedMath ? lhs >> rhs : (uint32_t)((int32_t)lhs >> rhs);
        } else if (op == "==") result = lhs == rhs;
        else if (op == "!=") result = lhs != rhs;
        else if (op == "<") result = unsignedMath ? lhs < rhs : (int32_t)lhs < (int32_t)rhs;
        else if (op == ">") result = unsignedMath ? lhs > rhs : (int32_t)lhs > (int32_t)rhs;
        else if (op == "<=") result = unsignedMath ? lhs <= rhs : (int32_t)lhs <= (int32_t)rhs;
        else if (op == ">=") result = unsignedMath ? lhs >= rhs : (int32_t)lhs >= (int32_t)rhs;
        else if (op == "&&") result = lhs != 0u && rhs != 0u;
        else if (op == "||") result = lhs != 0u || rhs != 0u;
        else return false;
        const bool comparison = op == "==" || op == "!=" || op == "<" || op == ">" ||
                                op == "<=" || op == ">=" || op == "&&" || op == "||";
        replaceWithConstant(expression, result,
                            comparison ? NType{BaseType::I32, 0} : arithmetic);
        return true;
    }

    void simplifyAlgebra(ExprPtr& expression) {
        // Type-free x+0 elimination changes float signed-zero behavior and
        // may discard integer promotions. Typed constant folding above is safe.
        return;
        if (expression->kind != ExprKind::Binary) return;
        const std::string& op = expression->text;
        if (isConstant(expression->lhs) && !isFloatConstant(expression->lhs)) {
            const uint32_t value = expression->lhs->value;
            if (op == "+" && value == 0u) {
                replaceWithChild(expression, expression->rhs); return;
            }
            if (op == "&&" && value == 0u) {
                replaceWithConstant(expression, 0u, {BaseType::I32, 0}); return;
            }
            if (op == "||" && value != 0u) {
                replaceWithConstant(expression, 1u, {BaseType::I32, 0}); return;
            }
        }
        if (isConstant(expression->rhs) && !isFloatConstant(expression->rhs)) {
            const uint32_t value = expression->rhs->value;
            if ((op == "+" || op == "-") && value == 0u) {
                replaceWithChild(expression, expression->lhs); return;
            }
            if (op == "&&" && value == 0u && !hasSideEffects(expression->lhs.get())) {
                replaceWithConstant(expression, 0u, {BaseType::I32, 0}); return;
            }
        }
    }

    void optimizeExpression(ExprPtr& expression) {
        if (!expression) return;
        optimizeExpression(expression->lhs);
        optimizeExpression(expression->rhs);
        optimizeExpression(expression->third);
        for (ExprPtr& argument : expression->args) optimizeExpression(argument);

        NarmConstant typed;
        if (expression->kind!=ExprKind::Constant && narmEvaluateConstant(expression.get(),typed)) {
            replaceWithConstant(expression,typed.bits,typed.type);return;
        }
        if ((expression->lhs && expression->lhs->kind==ExprKind::Constant && expression->lhs->type.isWide()) ||
            (expression->rhs && expression->rhs->kind==ExprKind::Constant && expression->rhs->type.isWide()) ||
            (expression->kind==ExprKind::Cast && expression->type.isWide())) return;
        if (expression->kind == ExprKind::Unary && foldUnary(expression)) return;
        if (expression->kind == ExprKind::Binary) {
            if (foldBinary(expression)) return;
            simplifyAlgebra(expression);
            return;
        }
        // The result has the arms' common type (e.g. 0 ? 1u : short_value is
        // unsigned).  This type-free pass can only prove that for two constant
        // arms of the same type; other constant conditions are left to code
        // generation, which converts the selected arm and drops the other.
        if (expression->kind == ExprKind::Conditional && isConstant(expression->lhs) &&
            isConstant(expression->rhs) && isConstant(expression->third) &&
            sameNType(expression->rhs->type, expression->third->type)) {
            ExprPtr selected = truthValue(expression->lhs) ? std::move(expression->rhs)
                                                           : std::move(expression->third);
            expression = std::move(selected);
            changed_ = true;
            return;
        }
        if (expression->kind == ExprKind::Cast && isConstant(expression->lhs)) {
            const NType target = expression->type;
            uint32_t value = expression->lhs->value;
            if (target.isFloat()) {
                float converted = expression->lhs->type.isFloat()
                                    ? constantFloat(expression->lhs)
                                    : (expression->lhs->type.isUnsigned()
                                         ? (float)value : (float)(int32_t)value);
                replaceWithConstant(expression, floatBits(converted), target);
            } else if (!target.isPointer() && !target.isArray()) {
                if (expression->lhs->type.isFloat()) {
                    const float source = constantFloat(expression->lhs);
                    if (!std::isfinite(source)) return;
                    if (target.isUnsigned()) {
                        if ((double)source < 0.0 || (double)source >= 4294967296.0) return;
                        value = (uint32_t)source;
                    } else {
                        if ((double)source < -2147483648.0 ||
                            (double)source >= 2147483648.0) return;
                        value = (uint32_t)(int32_t)source;
                    }
                }
                if (target.scalarBytes() == 1u) {
                    value &= 0xffu;
                    if (target.base == BaseType::I8) value = (uint32_t)(int32_t)(int8_t)value;
                } else if (target.scalarBytes() == 2u) {
                    value &= 0xffffu;
                    if (target.base == BaseType::I16) value = (uint32_t)(int32_t)(int16_t)value;
                }
                replaceWithConstant(expression, value, target);
            }
        }
    }

    static StmtPtr makeEmpty(const Token& where) {
        auto empty = std::make_unique<Stmt>();
        empty->kind = StmtKind::Empty;
        empty->where = where;
        return empty;
    }

    static StmtPtr scopedStatement(StmtPtr selected, const Token& where) {
        if (!selected) return makeEmpty(where);
        if (selected->kind == StmtKind::Block) return selected;
        auto block = std::make_unique<Stmt>();
        block->kind = StmtKind::Block;
        block->where = where;
        block->statements.push_back(std::move(selected));
        return block;
    }

    void optimizeStatement(StmtPtr& statement) {
        if (!statement) return;
        optimizeExpression(statement->init);
        for (AggregateInitializer& init : statement->aggregateInitializers)
            optimizeExpression(init.value);
        optimizeExpression(statement->expr);
        optimizeExpression(statement->expr2);
        optimizeExpression(statement->expr3);
        for (StmtPtr& child : statement->statements) optimizeStatement(child);
        optimizeStatement(statement->body);
        optimizeStatement(statement->other);

        if (statement->kind == StmtKind::Expression &&
            !hasSideEffects(statement->expr.get())) {
            statement = makeEmpty(statement->where);
            changed_ = true;
            return;
        }
        if (statement->kind == StmtKind::If && isConstant(statement->expr)) {
            const Token where = statement->where;
            StmtPtr selected = truthValue(statement->expr)
                                 ? std::move(statement->body)
                                 : std::move(statement->other);
            statement = scopedStatement(std::move(selected), where);
            changed_ = true;
            return;
        }
        if (statement->kind == StmtKind::While && isConstant(statement->expr) &&
            !truthValue(statement->expr)) {
            statement = makeEmpty(statement->where);
            changed_ = true;
            return;
        }
        if ((statement->kind == StmtKind::Block ||
             statement->kind == StmtKind::DeclarationList) && level_ >= 2) {
            auto& items = statement->statements;
            items.erase(std::remove_if(items.begin(), items.end(), [](const StmtPtr& item) {
                return item && item->kind == StmtKind::Empty;
            }), items.end());
            if (statement->kind == StmtKind::Block) {
                std::vector<StmtPtr> flattened;
                flattened.reserve(items.size());
                for (StmtPtr& item : items) {
                    if (item && item->kind == StmtKind::DeclarationList) {
                        for (StmtPtr& declaration : item->statements)
                            flattened.push_back(std::move(declaration));
                        changed_ = true;
                    } else {
                        flattened.push_back(std::move(item));
                    }
                }
                items = std::move(flattened);
            }
        }
    }
};

enum class FixupKind { BranchWide, Call };

struct CodeFixup {
    size_t offset = 0;
    std::string label;
    FixupKind kind = FixupKind::BranchWide;
};

class ThumbEmitter {
public:
    std::vector<uint8_t> code;

    uint32_t offset() const { return static_cast<uint32_t>(code.size()); }

    void label(const std::string& name) {
        if (!labels_.emplace(name, offset()).second)
            throw CompileError("internal error: duplicate native label '" + name + "'");
    }

    void emit16(uint16_t value) {
        code.push_back(static_cast<uint8_t>(value));
        code.push_back(static_cast<uint8_t>(value >> 8));
    }

    void patch() {
        for (const CodeFixup& fixup : fixups_) {
            auto found = labels_.find(fixup.label);
            if (found == labels_.end())
                throw CompileError("undefined native function/label '" + fixup.label + "'");
            encodeBranchAt(fixup.offset, found->second, fixup.kind == FixupKind::Call);
        }
    }

    void movReg(unsigned dst, unsigned src) {
        checkReg(dst); checkReg(src);
        emit16(static_cast<uint16_t>(0x4600u | ((dst & 8u) << 4) | (src << 3) | (dst & 7u)));
    }

    void movImm(unsigned dst, uint32_t value) {
        if (dst < 8 && value <= 255u) {
            emit16(static_cast<uint16_t>(0x2000u | (dst << 8) | value));
            return;
        }
        movw(dst, static_cast<uint16_t>(value));
        if (value >> 16) movt(dst, static_cast<uint16_t>(value >> 16));
    }

    void movw(unsigned dst, uint16_t imm) { emitMovWide(0xF240u, dst, imm); }
    void movt(unsigned dst, uint16_t imm) { emitMovWide(0xF2C0u, dst, imm); }

    void add(unsigned dst, unsigned lhs, unsigned rhs) {
        checkLow(dst); checkLow(lhs); checkLow(rhs);
        emit16(static_cast<uint16_t>(0x1800u | (rhs << 6) | (lhs << 3) | dst));
    }

    void sub(unsigned dst, unsigned lhs, unsigned rhs) {
        checkLow(dst); checkLow(lhs); checkLow(rhs);
        emit16(static_cast<uint16_t>(0x1A00u | (rhs << 6) | (lhs << 3) | dst));
    }

    void addImm(unsigned dst, uint8_t value) {
        checkLow(dst);
        emit16(static_cast<uint16_t>(0x3000u | (dst << 8) | value));
    }

    void subImm(unsigned dst, uint8_t value) {
        checkLow(dst);
        emit16(static_cast<uint16_t>(0x3800u | (dst << 8) | value));
    }

    void lslImm(unsigned dst, unsigned src, uint8_t amount) {
        checkLow(dst); checkLow(src);
        if (amount > 31u) throw CompileError("internal error: invalid immediate shift");
        emit16(static_cast<uint16_t>((amount << 6) | (src << 3) | dst));
    }

    void lsrImm(unsigned dst, unsigned src, uint8_t amount) {
        checkLow(dst); checkLow(src);
        if (amount == 0u || amount > 31u)
            throw CompileError("internal error: invalid immediate logical shift");
        emit16(static_cast<uint16_t>(0x0800u | (amount << 6) | (src << 3) | dst));
    }

    void asrImm(unsigned dst, unsigned src, uint8_t amount) {
        checkLow(dst); checkLow(src);
        if (amount == 0u || amount > 31u)
            throw CompileError("internal error: invalid immediate arithmetic shift");
        emit16(static_cast<uint16_t>(0x1000u | (amount << 6) | (src << 3) | dst));
    }

    void mul(unsigned dst, unsigned rhs) { dataOp(0x4340u, dst, rhs); }
    void addCarry(unsigned dst, unsigned rhs) { dataOp(0x4140u, dst, rhs); }
    void subtractBorrow(unsigned dst, unsigned rhs) { dataOp(0x4180u, dst, rhs); }
    void bitAnd(unsigned dst, unsigned rhs) { dataOp(0x4000u, dst, rhs); }
    void bitXor(unsigned dst, unsigned rhs) { dataOp(0x4040u, dst, rhs); }
    void lsl(unsigned dst, unsigned rhs) { dataOp(0x4080u, dst, rhs); }
    void lsr(unsigned dst, unsigned rhs) { dataOp(0x40C0u, dst, rhs); }
    void asr(unsigned dst, unsigned rhs) { dataOp(0x4100u, dst, rhs); }
    void bitOr(unsigned dst, unsigned rhs) { dataOp(0x4300u, dst, rhs); }
    void bitNot(unsigned dst) { checkLow(dst); emit16(static_cast<uint16_t>(0x43C0u | (dst << 3) | dst)); }
    void negate(unsigned dst) { checkLow(dst); emit16(static_cast<uint16_t>(0x4240u | (dst << 3) | dst)); }

    void divide(unsigned dst, unsigned lhs, unsigned rhs, bool isUnsigned) {
        checkLow(dst); checkLow(lhs); checkLow(rhs);
        emit16(static_cast<uint16_t>((isUnsigned ? 0xFBB0u : 0xFB90u) | lhs));
        emit16(static_cast<uint16_t>(0xF0F0u | (dst << 8) | rhs));
    }

    void multiplySubtract(unsigned dst, unsigned lhs, unsigned rhs, unsigned accumulator) {
        checkReg(dst); checkReg(lhs); checkReg(rhs); checkReg(accumulator);
        emit16(static_cast<uint16_t>(0xFB00u | lhs));
        emit16(static_cast<uint16_t>((accumulator << 12) | (dst << 8) | 0x0010u | rhs));
    }

    void multiplyLong(unsigned lo, unsigned hi, unsigned lhs, unsigned rhs, bool isSigned) {
        checkLow(lo); checkLow(hi); checkLow(lhs); checkLow(rhs);
        emit16(static_cast<uint16_t>((isSigned ? 0xFB80u : 0xFBA0u) | lhs));
        emit16(static_cast<uint16_t>((lo << 12) | (hi << 8) | rhs));
    }

    void multiplyAdd(unsigned dst, unsigned lhs, unsigned rhs, unsigned accumulator) {
        checkLow(dst); checkLow(lhs); checkLow(rhs); checkLow(accumulator);
        emit16(static_cast<uint16_t>(0xFB00u | lhs));
        emit16(static_cast<uint16_t>((accumulator << 12) | (dst << 8) | rhs));
    }

    void addShifted(unsigned dst, unsigned lhs, unsigned rhs, unsigned shift) {
        checkLow(dst); checkLow(lhs); checkLow(rhs);
        if (shift > 31u) throw CompileError("internal error: invalid scaled address");
        emit16(static_cast<uint16_t>(0xEB00u | lhs));
        emit16(static_cast<uint16_t>(((shift >> 2) << 12) | (dst << 8) |
                                     ((shift & 3u) << 6) | rhs));
    }

    void reverseBytes(unsigned dst, unsigned src) {
        checkLow(dst); checkLow(src);
        emit16(static_cast<uint16_t>(0xBA00u | (src << 3) | dst));
    }

    void reverseBits(unsigned dst, unsigned src) {
        checkLow(dst); checkLow(src);
        emit16(static_cast<uint16_t>(0xFA90u | src));
        emit16(static_cast<uint16_t>(0xF0A0u | (dst << 8) | src));
    }

    void countLeadingZeros(unsigned dst, unsigned src) {
        checkLow(dst); checkLow(src);
        emit16(static_cast<uint16_t>(0xFAB0u | src));
        emit16(static_cast<uint16_t>(0xF080u | (dst << 8) | src));
    }

    void cmpReg(unsigned lhs, unsigned rhs) {
        checkLow(lhs); checkLow(rhs);
        emit16(static_cast<uint16_t>(0x4280u | (rhs << 3) | lhs));
    }

    void cmpImm(unsigned reg, uint8_t value) {
        checkLow(reg);
        emit16(static_cast<uint16_t>(0x2800u | (reg << 8) | value));
    }

    void load(unsigned dst, unsigned base, uint32_t byteOffset = 0) {
        checkLow(dst); checkLow(base);
        if ((byteOffset & 3u) || byteOffset > 124u)
            throw CompileError("internal error: Thumb short load offset is out of range");
        emit16(static_cast<uint16_t>(0x6800u | ((byteOffset / 4u) << 6) | (base << 3) | dst));
    }

    void store(unsigned src, unsigned base, uint32_t byteOffset = 0) {
        checkLow(src); checkLow(base);
        if ((byteOffset & 3u) || byteOffset > 124u)
            throw CompileError("internal error: Thumb short store offset is out of range");
        emit16(static_cast<uint16_t>(0x6000u | ((byteOffset / 4u) << 6) | (base << 3) | src));
    }

    // Thumb-2 T3 immediate-offset forms: any base register, 0..4095 bytes.
    enum : uint16_t { kLdrW = 0xF8D0u, kStrW = 0xF8C0u, kLdrbW = 0xF890u, kStrbW = 0xF880u,
                      kLdrhW = 0xF8B0u, kStrhW = 0xF8A0u, kLdrsbW = 0xF990u, kLdrshW = 0xF9B0u };
    void memoryImm12(uint16_t opcode, unsigned rt, unsigned rn, uint32_t byteOffset) {
        checkReg(rt); checkReg(rn);
        if (byteOffset > 4095u || rt == 13u || rt == 15u || rn == 15u)
            throw CompileError("internal error: Thumb-2 imm12 memory operand is out of range");
        emit16(static_cast<uint16_t>(opcode | rn));
        emit16(static_cast<uint16_t>((rt << 12) | byteOffset));
    }

    void loadByte(unsigned dst, unsigned base, uint32_t byteOffset = 0) {
        checkLow(dst); checkLow(base);
        if (byteOffset > 31u)
            throw CompileError("internal error: Thumb byte-load offset is out of range");
        emit16(static_cast<uint16_t>(0x7800u | (byteOffset << 6) | (base << 3) | dst));
    }

    void storeByte(unsigned src, unsigned base, uint32_t byteOffset = 0) {
        checkLow(src); checkLow(base);
        if (byteOffset > 31u)
            throw CompileError("internal error: Thumb byte-store offset is out of range");
        emit16(static_cast<uint16_t>(0x7000u | (byteOffset << 6) | (base << 3) | src));
    }

    void loadHalf(unsigned dst, unsigned base, uint32_t byteOffset = 0) {
        checkLow(dst); checkLow(base);
        if ((byteOffset & 1u) || byteOffset > 62u)
            throw CompileError("internal error: Thumb halfword-load offset is out of range");
        emit16(static_cast<uint16_t>(0x8800u | ((byteOffset / 2u) << 6) | (base << 3) | dst));
    }

    void storeHalf(unsigned src, unsigned base, uint32_t byteOffset = 0) {
        checkLow(src); checkLow(base);
        if ((byteOffset & 1u) || byteOffset > 62u)
            throw CompileError("internal error: Thumb halfword-store offset is out of range");
        emit16(static_cast<uint16_t>(0x8000u | ((byteOffset / 2u) << 6) | (base << 3) | src));
    }

    void signExtendByte(unsigned dst, unsigned src) {
        checkLow(dst); checkLow(src);
        emit16(static_cast<uint16_t>(0xB240u | (src << 3) | dst));
    }

    void signExtendHalf(unsigned dst, unsigned src) {
        checkLow(dst); checkLow(src);
        emit16(static_cast<uint16_t>(0xB200u | (src << 3) | dst));
    }

    void bitfieldExtract(unsigned dst, unsigned src, uint8_t lsb, uint8_t width, bool isSigned) {
        checkReg(dst); checkReg(src);
        if (!width || width > 32u || static_cast<unsigned>(lsb) + width > 32u)
            throw CompileError("internal error: invalid bit-field extraction");
        emit16(static_cast<uint16_t>((isSigned ? 0xF340u : 0xF3C0u) | src));
        emit16(static_cast<uint16_t>(((lsb >> 2) << 12) | (dst << 8) |
                                     ((lsb & 3u) << 6) | (width - 1u)));
    }

    void bitfieldInsert(unsigned dst, unsigned src, uint8_t lsb, uint8_t width) {
        checkReg(dst); checkReg(src);
        if (!width || width > 32u || static_cast<unsigned>(lsb) + width > 32u)
            throw CompileError("internal error: invalid bit-field insertion");
        uint8_t msb = static_cast<uint8_t>(lsb + width - 1u);
        emit16(static_cast<uint16_t>(0xF360u | src));
        emit16(static_cast<uint16_t>(((lsb >> 2) << 12) | (dst << 8) |
                                     ((lsb & 3u) << 6) | msb));
    }

    void loadSignedByte(unsigned dst, unsigned base, uint32_t byteOffset = 0) {
        checkReg(dst); checkReg(base);
        if (byteOffset > 4095u)
            throw CompileError("internal error: Thumb signed-byte load offset is out of range");
        emit16(static_cast<uint16_t>(0xF990u | base));
        emit16(static_cast<uint16_t>((dst << 12) | byteOffset));
    }

    void loadSignedHalf(unsigned dst, unsigned base, uint32_t byteOffset = 0) {
        checkReg(dst); checkReg(base);
        if (byteOffset > 4095u)
            throw CompileError("internal error: Thumb signed-halfword load offset is out of range");
        emit16(static_cast<uint16_t>(0xF9B0u | base));
        emit16(static_cast<uint16_t>((dst << 12) | byteOffset));
    }

    // FPv5-SP instructions used by Cortex-M33.  NARM's internal function ABI
    // is AAPCS base/softfp: float bit patterns cross calls in r0-r3, while
    // arithmetic is performed in caller-saved s0/s1 just like GCC softfp.
    void vmovS0FromR0() { emit16(0xEE00u); emit16(0x0A10u); }
    void vmovS1FromR1() { emit16(0xEE00u); emit16(0x1A90u); }
    void vmovR0FromS0() { emit16(0xEE10u); emit16(0x0A10u); }
    void vaddF32() { emit16(0xEE30u); emit16(0x0A20u); }
    void vsubF32() { emit16(0xEE30u); emit16(0x0A60u); }
    void vmulF32() { emit16(0xEE20u); emit16(0x0A20u); }
    void vdivF32() { emit16(0xEE80u); emit16(0x0A20u); }
    void vnegF32() { emit16(0xEEB1u); emit16(0x0A40u); }
    void vcvtS0F32FromS32() { emit16(0xEEB8u); emit16(0x0AC0u); }
    void vcvtS0F32FromU32() { emit16(0xEEB8u); emit16(0x0A40u); }
    void vcvtS1F32FromS32() { emit16(0xEEF8u); emit16(0x0AE0u); }
    void vcvtS1F32FromU32() { emit16(0xEEF8u); emit16(0x0A60u); }
    void vcvtS0S32FromF32() { emit16(0xEEBDu); emit16(0x0AC0u); }
    void vcvtS0U32FromF32() { emit16(0xEEBCu); emit16(0x0AC0u); }
    void vcmpF32() { emit16(0xEEB4u); emit16(0x0A60u); }
    void vcmpF32Zero() { emit16(0xEEB5u); emit16(0x0AC0u); }
    void vmrsFlags() { emit16(0xEEF1u); emit16(0xFA10u); }

    void floatMove(unsigned dst,unsigned src) {
        checkFloat(dst);checkFloat(src);
        emit16(static_cast<uint16_t>(0xEEB0u|((dst&1u)<<6)));
        emit16(static_cast<uint16_t>(((dst>>1)<<12)|0x0A40u|((src&1u)<<5)|(src>>1)));
    }
    void saveLocalRegisters(unsigned fpWords,bool restore=false) {
        if(fpWords) {
            emit16(restore?0xECBDu:0xED2Du);
            emit16(static_cast<uint16_t>(0x8A00u|fpWords));
        }
    }
    void saveExtraCore(bool restore=false) {
        emit16(restore?0xE8BDu:0xE92Du);emit16(0x0840u); // r6,r11
    }

    // Expression temporaries use only the AAPCS caller-saved s0-s15 bank.
    // Never contract multiply/add: the source has a rounding step after each.
    // VMOV.F32 Sd,#imm for values (+-)(16..31)/16 * 2^(-3..4); false otherwise.
    bool floatImmediate(unsigned dst, uint32_t bits) {
        checkFloat(dst);
        if (bits & 0x7ffffu) return false;
        const uint32_t b = (bits >> 29) & 1u;
        if (((bits >> 30) & 1u) == b) return false;
        const uint32_t replicated = (bits >> 25) & 0x1fu;
        if (replicated != (b ? 0x1fu : 0u)) return false;
        const uint32_t imm8 = ((bits >> 31) << 7) | (b << 6) | ((bits >> 19) & 0x3fu);
        emit16(static_cast<uint16_t>(0xEEB0u | ((dst & 1u) << 6) | (imm8 >> 4)));
        emit16(static_cast<uint16_t>(((dst >> 1) << 12) | 0x0A00u | (imm8 & 15u)));
        return true;
    }

    void floatFromCore(unsigned dst, unsigned src) {
        checkFloat(dst); checkReg(src);
        emit16(static_cast<uint16_t>(0xEE00u | (dst >> 1)));
        emit16(static_cast<uint16_t>((src << 12) | 0x0A10u | ((dst & 1u) << 7)));
    }

    void floatToCore(unsigned dst, unsigned src) {
        checkReg(dst); checkFloat(src);
        emit16(static_cast<uint16_t>(0xEE10u | (src >> 1)));
        emit16(static_cast<uint16_t>((dst << 12) | 0x0A10u | ((src & 1u) << 7)));
    }

    void floatLoad(unsigned dst, unsigned base, uint32_t offset = 0) {
        checkFloat(dst); checkReg(base);
        if ((offset & 3u) || offset > 1020u)
            throw CompileError("internal error: invalid VLDR offset");
        emit16(static_cast<uint16_t>(0xED90u | ((dst & 1u) << 6) | base));
        emit16(static_cast<uint16_t>(((dst >> 1) << 12) | 0x0A00u | (offset >> 2)));
    }

    void floatBinary(const std::string& op, unsigned dst, unsigned lhs, unsigned rhs) {
        checkFloat(dst); checkFloat(lhs); checkFloat(rhs);
        uint16_t first = op == "*" ? 0xEE20u : op == "/" ? 0xEE80u : 0xEE30u;
        emit16(static_cast<uint16_t>(first | ((dst & 1u) << 6) | (lhs >> 1)));
        emit16(static_cast<uint16_t>(((dst >> 1) << 12) | 0x0A00u |
                   ((lhs & 1u) << 7) | ((rhs & 1u) << 5) | (rhs >> 1) | (op == "-" ? 0x40u : 0u)));
    }

    void floatUnary(unsigned reg, bool squareRoot) {
        checkFloat(reg);
        emit16(static_cast<uint16_t>(0xEEB1u | ((reg & 1u) << 6)));
        emit16(static_cast<uint16_t>(((reg >> 1) << 12) | (squareRoot ? 0x0AC0u : 0x0A40u) |
                                     ((reg & 1u) << 5) | (reg >> 1)));
    }

    void floatFromInteger(unsigned reg, bool isUnsigned) {
        checkFloat(reg);
        emit16(static_cast<uint16_t>(0xEEB8u | ((reg & 1u) << 6)));
        emit16(static_cast<uint16_t>(((reg >> 1) << 12) | (isUnsigned ? 0x0A40u : 0x0AC0u) |
                                     ((reg & 1u) << 5) | (reg >> 1)));
    }

    void floatCompare(unsigned lhs, unsigned rhs) {
        checkFloat(lhs); checkFloat(rhs);
        emit16(static_cast<uint16_t>(0xEEB4u | ((lhs & 1u) << 6)));
        emit16(static_cast<uint16_t>(((lhs >> 1) << 12) | 0x0A40u |
                                     ((rhs & 1u) << 5) | (rhs >> 1)));
    }

    void pushR4R5R7Lr() { emit16(0xB5B0u); }
    void popR4R5R7Pc() { emit16(0xBDB0u); }
    void pushR4Lr() { emit16(0xB510u); }
    void popR4Pc() { emit16(0xBD10u); }
    void pushR0ToR3() { emit16(0xB40Fu); }
    void bxLr() { emit16(0x4770u); }
    void blx(unsigned reg) { checkLow(reg); emit16(static_cast<uint16_t>(0x4780u | (reg << 3))); }
    void nop() { emit16(0xBF00u); }

    void adjustSp(uint32_t bytes, bool subtract) {
        if (bytes & 3u) throw CompileError("internal error: unaligned stack adjustment");
        while (bytes) {
            uint32_t chunk = std::min<uint32_t>(bytes, 508u);
            emit16(static_cast<uint16_t>((subtract ? 0xB080u : 0xB000u) | (chunk / 4u)));
            bytes -= chunk;
        }
    }

    void branch(const std::string& target) {
        fixups_.push_back({code.size(), target, FixupKind::BranchWide});
        emit16(0); emit16(0);
    }

    void call(const std::string& target) {
        fixups_.push_back({code.size(), target, FixupKind::Call});
        emit16(0); emit16(0);
    }

    // Emit "if condition is false, branch target".  A short inverted branch
    // skips a range-independent B.W, so control-flow size never affects
    // correctness and no second relaxation pass is necessary.
    void branchIf(unsigned condition, const std::string& target) {
        if (condition > 13u) throw CompileError("internal error: invalid Thumb condition");
        unsigned inverse = condition ^ 1u;
        emit16(static_cast<uint16_t>(0xD000u | (inverse << 8) | 1u));
        branch(target);
    }

private:
    std::unordered_map<std::string, uint32_t> labels_;
    std::vector<CodeFixup> fixups_;

    static void checkFloat(unsigned reg) {
        if (reg > 31u) throw CompileError("internal error: invalid FPU register");
    }

    static void checkReg(unsigned reg) {
        if (reg > 15u) throw CompileError("internal error: invalid ARM register");
    }

    static void checkLow(unsigned reg) {
        if (reg > 7u) throw CompileError("internal error: instruction needs a low ARM register");
    }

    void dataOp(uint16_t base, unsigned dst, unsigned rhs) {
        checkLow(dst); checkLow(rhs);
        emit16(static_cast<uint16_t>(base | (rhs << 3) | dst));
    }

    void emitMovWide(uint16_t base, unsigned dst, uint16_t imm) {
        checkReg(dst);
        uint16_t first = static_cast<uint16_t>(base | (((imm >> 11) & 1u) << 10) | ((imm >> 12) & 0x000Fu));
        uint16_t second = static_cast<uint16_t>(((imm >> 8) & 7u) << 12 | (dst << 8) | (imm & 0xFFu));
        emit16(first);
        emit16(second);
    }

    void encodeBranchAt(size_t at, uint32_t target, bool link) {
        int64_t delta = static_cast<int64_t>(target) - static_cast<int64_t>(at + 4u);
        if ((delta & 1) != 0 || delta < -16777216ll || delta > 16777214ll)
            throw CompileError("native branch target is out of Thumb-2 range");
        uint32_t bits = static_cast<uint32_t>(delta) & 0x01FFFFFFu;
        uint32_t s = (bits >> 24) & 1u;
        uint32_t i1 = (bits >> 23) & 1u;
        uint32_t i2 = (bits >> 22) & 1u;
        uint32_t j1 = (~(i1 ^ s)) & 1u;
        uint32_t j2 = (~(i2 ^ s)) & 1u;
        uint16_t first = static_cast<uint16_t>(0xF000u | (s << 10) | ((bits >> 12) & 0x03FFu));
        uint16_t secondBase = link ? 0xD000u : 0x9000u;
        uint16_t second = static_cast<uint16_t>(secondBase | (j1 << 13) | (j2 << 11) |
                                                ((bits >> 1) & 0x07FFu));
        write16(at, first);
        write16(at + 2u, second);
    }

    void write16(size_t at, uint16_t value) {
        code.at(at) = static_cast<uint8_t>(value);
        code.at(at + 1u) = static_cast<uint8_t>(value >> 8);
    }
};

// Image format 2 section types (native_image.h). The four code sections
// come first, in the order of NativeCodegen's code-section numbers.
static constexpr uint8_t kSectionCodeFlash = 1;
static constexpr uint8_t kSectionCodePsram = 2;
static constexpr uint8_t kSectionCodeSram = 3;
static constexpr uint8_t kSectionCodeSramPrefer = 4;
static constexpr uint8_t kSectionRodata = 5;
static constexpr uint8_t kSectionData = 6;
static constexpr uint8_t kSectionFastData = 7;
static constexpr uint8_t kSectionFlagPrefer = 1;
static constexpr uint8_t kRelocAddress = 1;
static constexpr uint8_t kRelocThumbFunc = 2;
static constexpr unsigned kCodeSections = 4;

struct NativeRelocation {
    uint32_t patchOffset = 0;
    uint32_t targetAddend = 0;
    uint8_t patchSection = 0;
    uint8_t targetSection = 0;
    uint8_t kind = 0;
};

struct NativeImport {
    uint32_t serviceId = 0;
    uint16_t minimumVersion = 1;

    bool operator<(const NativeImport& other) const {
        if (serviceId != other.serviceId) return serviceId < other.serviceId;
        return minimumVersion < other.minimumVersion;
    }
};

struct NativeOutput {
    // Indexed by code section: flash, PSRAM, SRAM, preferred SRAM.
    std::array<std::vector<uint8_t>, kCodeSections> code;
    std::array<uint32_t, kCodeSections> codeZeroBytes{};
    std::vector<uint8_t> roData;
    std::vector<uint8_t> data;
    std::vector<uint8_t> fastData;
    uint32_t bssBytes = 0;
    uint32_t fastBssBytes = 0;
    bool fastDataPrefer = true;   // no __sram variable needs the fast block
    uint32_t capabilitiesLow = 0;
    uint16_t apiMinor = 0;
    bool usesFpu = false;
    std::vector<NativeRelocation> relocations;
    std::vector<NativeImport> imports;
};

struct VariableLocation {
    NType type;
    bool global = false;
    uint32_t offset = 0;
    uint8_t base = 9;        // globals: r8 read-only, r9 data, r11 fast data
    bool readOnly = false;
    bool rx = false;         // offset identifies an address slot in DATA
};

class NativeCodegen {
public:
    explicit NativeCodegen(Program& program, unsigned optimizationLevel = 0)
        : program_(program), optimizationLevel_(optimizationLevel) {}

    NativeOutput compile() {
        validateProgram();
        layoutGlobals();
        for (Function& function : program_.functions) if (function.defined) layoutFunction(function);

        NativeOutput result;
        for (unsigned section = 0; section < kCodeSections; ++section) {
            out_ = ThumbEmitter{};
            memoryHelpers_.clear();
            emittingSection_ = section;
            if (section == 0) emitEntry();
            emitTextSection();
            result.code[section] = std::move(out_.code);
        }
        finishGlobals(result);
        for (const FunctionRelocation& pending : functionRelocations_) {
            auto found = functionOffsets_.find(pending.functionName);
            if (found == functionOffsets_.end())
                throw CompileError("internal error: missing function relocation target '" + pending.functionName + "'");
            relocations_[pending.relocationIndex].targetAddend = found->second;
        }
        result.roData = std::move(roData_);
        result.data = std::move(data_);
        result.fastData = std::move(fastData_);
        result.bssBytes = bssBytes_;
        result.fastBssBytes = fastBssBytes_;
        result.fastDataPrefer = !fastDataExact_;
        result.capabilitiesLow = capabilitiesLow_;
        result.apiMinor = apiMinor_;
        result.usesFpu = usesFpu_;
        result.relocations = std::move(relocations_);
        result.imports.assign(imports_.begin(), imports_.end());
        return result;
    }

private:
    void emitTextSection() {
        for (Function& function : program_.functions)
            if (function.defined && codeSection(function) == emittingSection_) emitFunction(function);
        for (const std::string& helper : memoryHelpers_) {
            if (helper == "yield" || helper == "yield_fp") emitYieldHelper(helper == "yield_fp");
            else emitMemoryHelper(helper);
        }
        out_.patch();
    }

    static constexpr uint32_t kGpuCapability = 64u;
    static constexpr uint32_t kKeyboardCapability = 2u;
    static constexpr uint32_t kMouseCapability = 32u;
    static constexpr uint32_t kAudioCapability = 4u;
    static constexpr uint32_t kFileCapability = 8u;
    static constexpr uint32_t kUsbStorageCapability = 16u;
    static constexpr uint32_t kKeyboardInterface = 0x0100u;
    static constexpr uint32_t kMouseInterface = 0x0101u;
    static constexpr uint32_t kAudioInterface = 0x0700u;
    static constexpr uint32_t kFileInterface = 0x0300u;
    static constexpr uint32_t kGpuInterface = 0x0500u;

    enum class BuiltinArgKind { U32, Pointer };

    Program& program_;
    unsigned optimizationLevel_ = 0;
    ThumbEmitter out_;
    Function* function_ = nullptr;
    std::vector<std::unordered_map<std::string, VariableLocation>> scopes_;
    std::vector<std::string> breakLabels_;
    std::vector<std::string> continueLabels_;
    std::vector<std::unordered_map<const Stmt*, std::string>> switchLabels_;
    std::vector<uint8_t> data_;
    std::vector<uint8_t> fastData_;
    std::vector<uint8_t> roData_;
    std::vector<uint32_t> stringOffsets_;   // in the read-only block
    uint32_t bssBytes_ = 0;
    uint32_t fastBssBytes_ = 0;
    bool fastDataExact_ = false;
    unsigned emittingSection_ = 0;

    // Code section of a function: 0 flash (the default), 1 PSRAM, 2 SRAM,
    // 3 preferred SRAM.
    static unsigned codeSection(const Function& function) {
        switch (function.placement) {
            case Placement::Psram: return 1;
            case Placement::Sram: return 2;
            case Placement::PreferSram: return 3;
            default: return 0;
        }
    }

    static const char* codeSectionName(unsigned section) {
        static const char* const names[kCodeSections] = {"flash", "psram", "sram", "prefer"};
        return names[section];
    }

    static uint8_t spaceRegister(Space space) {
        return space == Space::Fast ? 11u : space == Space::Ro ? 8u : 9u;
    }

    static uint8_t spaceSection(Space space) {
        return space == Space::Fast ? kSectionFastData : space == Space::Ro ? kSectionRodata : kSectionData;
    }

    static uint8_t globalSection(const Global& global) {
        if (global.placement == Placement::SramRx) return kSectionCodeSram;
        if (global.placement == Placement::PsramRx) return kSectionCodePsram;
        return spaceSection(global.space);
    }

    static VariableLocation globalLocation(const Global& global) {
        VariableLocation location{global.type, true, global.arenaOffset};
        location.base = spaceRegister(global.space);
        location.rx = isRxPlacement(global.placement);
        if (location.rx) location.offset = global.rxSlot;
        location.readOnly = global.isConst || location.rx;
        return location;
    }

    std::vector<uint8_t>& spaceBytes(Space space) {
        return space == Space::Fast ? fastData_ : space == Space::Ro ? roData_ : data_;
    }

    // Follow direct array decay, address-of, casts and pointer arithmetic.
    // A pointer read from a variable may refer to a different object.
    void rejectReadOnlyDestination(Expr* address) {
        if (address->kind == ExprKind::Cast)
            return rejectReadOnlyDestination(address->lhs.get());
        if (address->kind == ExprKind::Unary && address->text == "&")
            return rejectReadOnlyStore(address->lhs.get());
        if (address->kind == ExprKind::Binary && (address->text == "+" || address->text == "-")) {
            if (inferExpressionType(address->lhs.get()).decayed().isPointer())
                return rejectReadOnlyDestination(address->lhs.get());
            if (address->text == "+") return rejectReadOnlyDestination(address->rhs.get());
            return;
        }
        if (inferExpressionType(address).isArray()) rejectReadOnlyStore(address);
    }

    void rejectReadOnlyStore(const Expr* target) {
        const Expr* expression = target;
        while (expression) {
            if (expression->kind == ExprKind::Variable) {
                VariableLocation location;
                if (tryLookupVariable(expression->text, location) && location.readOnly) {
                    if (location.rx)
                        failAt(target->where, "cannot write directly to RX array '" + expression->text +
                                              "', use narm_code_write");
                    failAt(target->where, "cannot write to const '" + expression->text + "'");
                }
                return;
            }
            if (expression->kind == ExprKind::Member && !expression->postfix) {
                expression = expression->lhs.get();
                continue;
            }
            if (expression->kind == ExprKind::Index || expression->kind == ExprKind::Member ||
                (expression->kind == ExprKind::Unary && expression->text == "*"))
                rejectReadOnlyDestination(expression->lhs.get());
            return;
        }
    }
    uint32_t capabilitiesLow_ = 0;
    uint16_t apiMinor_ = 0;
    bool usesFpu_ = false;
    unsigned registerSpillDepth_ = 0;
    unsigned localSaveBytes_ = 0;
    std::set<std::string> memoryHelpers_;
#include "narmcc_registers.inc"
    std::vector<NativeRelocation> relocations_;
    std::set<NativeImport> imports_;
    std::unordered_map<std::string, uint32_t> functionPointerOffsets_;
    uint32_t nextLabel_ = 0;
    std::string epilogueLabel_;

    static uint32_t alignUp(uint32_t value, uint32_t alignment) {
        return (value + alignment - 1u) & ~(alignment - 1u);
    }

    std::string newLabel(const std::string& stem) {
        return ".L" + stem + '_' + std::to_string(nextLabel_++);
    }

    static std::string functionLabel(const std::string& name) { return ".fn." + name; }

    std::string userLabel(const std::string& name) const {
        return ".user." + function_->name + '.' + name;
    }

    void validateProgram() {
        const Function* main = findFunction("main");
        if (!main || !main->defined) throw CompileError("NARMCC: missing main() function");
        if (!main->params.empty()) failAt(main->where, "NARM main() must not take parameters");
        if (main->returnType.isPointer()) failAt(main->where, "NARM main() cannot return a pointer");

        std::unordered_set<std::string> topLevel;
        for (const Global& global : program_.globals) {
            if (!topLevel.insert(global.name).second)
                failAt(global.where, "duplicate top-level symbol '" + global.name + "'");
        }
        for (const Function& function : program_.functions) {
            if (!topLevel.insert(function.name).second)
                failAt(function.where, "top-level symbol conflicts with global '" + function.name + "'");
        }
    }

    Function* findFunction(const std::string& name) {
        for (Function& function : program_.functions) if (function.name == name) return &function;
        return nullptr;
    }

    const Function* findFunction(const std::string& name) const {
        for (const Function& function : program_.functions) if (function.name == name) return &function;
        return nullptr;
    }

    Global* findGlobal(const std::string& name) {
        for (Global& global : program_.globals) if (global.name == name) return &global;
        return nullptr;
    }

    const AggregateType* findAggregate(const std::string& tag) const {
        for (const AggregateType& aggregate : program_.aggregates)
            if (aggregate.tag == tag) return &aggregate;
        return nullptr;
    }

    void writeDataValue(const Global& global, uint32_t offset, uint64_t value, uint32_t bytes) {
        auto& data = spaceBytes(global.space);
        if (offset > data.size() || bytes > data.size() - offset)
            throw CompileError("internal error: initialized-data write overflow");
        for (uint32_t i = 0; i < bytes; ++i)
            data[offset + i] = static_cast<uint8_t>(value >> (i * 8u));
    }

    void collectFunctionPointers(const Expr* expression, unsigned callerSection,
                                 std::set<std::string>& names) const {
        if (!expression) return;
        if (expression->kind == ExprKind::Variable && findFunction(expression->text))
            names.insert(expression->text);
        const Function* callee = expression->kind == ExprKind::Call && !expression->text.empty()
                                     ? findFunction(expression->text) : nullptr;
        if (callee && callee->defined && codeSection(*callee) != callerSection) names.insert(callee->name);
        if (!callee) collectFunctionPointers(expression->lhs.get(), callerSection, names);
        collectFunctionPointers(expression->rhs.get(), callerSection, names);
        collectFunctionPointers(expression->third.get(), callerSection, names);
        for (const auto& argument : expression->args)
            collectFunctionPointers(argument.get(), callerSection, names);
    }

    void collectFunctionPointers(const Stmt* statement, unsigned callerSection,
                                 std::set<std::string>& names) const {
        if (!statement) return;
        collectFunctionPointers(statement->init.get(), callerSection, names);
        collectFunctionPointers(statement->expr.get(), callerSection, names);
        collectFunctionPointers(statement->expr2.get(), callerSection, names);
        collectFunctionPointers(statement->expr3.get(), callerSection, names);
        for (const auto& initializer : statement->aggregateInitializers)
            collectFunctionPointers(initializer.value.get(), callerSection, names);
        for (const std::string& symbol : statement->initSymbols)
            if (!symbol.empty()) names.insert(symbol);
        for (const auto& child : statement->statements)
            collectFunctionPointers(child.get(), callerSection, names);
        collectFunctionPointers(statement->body.get(), callerSection, names);
        collectFunctionPointers(statement->other.get(), callerSection, names);
    }

    void addFunctionRelocation(uint32_t offset, const Function& target, uint8_t patchSection) {
        relocations_.push_back({offset, 0, patchSection,
                                static_cast<uint8_t>(kSectionCodeFlash + codeSection(target)),
                                kRelocThumbFunc});
        functionRelocations_.push_back({relocations_.size() - 1u, target.name});
    }

    // Read-only data is placed once, so it may only hold addresses of flash
    // code and of other read-only data.
    bool readOnlyInitializerAllowed(const Global& global) {
        auto flashFunction = [&](const std::string& name) {
            const Function* function = findFunction(name);
            return function && codeSection(*function) == 0;
        };
        switch (global.initKind) {
            case GlobalInitKind::FunctionAddress:
                return flashFunction(global.initSymbol);
            case GlobalInitKind::Aggregate:
                for (const std::string& symbol : global.initSymbols)
                    if (!symbol.empty() && !flashFunction(symbol)) return false;
                return true;
            case GlobalInitKind::ArrayAddress:
            case GlobalInitKind::DataAddress:
                if (const Global* target = findGlobal(global.initSymbol)) return target->space == Space::Ro;
                return flashFunction(global.initSymbol);
            default:
                return true;
        }
    }

    void assignGlobalSpaces() {
        for (Global& global : program_.globals) {
            switch (global.placement) {
                // RX storage lives in code. Only its address slot lives in DATA.
                case Placement::SramRx:
                case Placement::PsramRx:
                    global.space = Space::Data;
                    apiMinor_ = std::max(apiMinor_, kCodeWriteApiMinor);
                    break;
                case Placement::Psram: global.space = Space::Data; break;
                case Placement::Sram:
                    global.space = Space::Fast;
                    fastDataExact_ = true;
                    break;
                case Placement::PreferSram: global.space = Space::Fast; break;
                case Placement::Flash: global.space = Space::Ro; break;
                default: global.space = global.isConst ? Space::Ro : Space::Data;
            }
        }
        for (bool changed = true; changed;) {
            changed = false;
            for (Global& global : program_.globals) {
                if (global.space != Space::Ro || readOnlyInitializerAllowed(global)) continue;
                if (global.placement == Placement::Flash)
                    failAt(global.where, "__flash data may only hold addresses of flash functions and const data");
                global.space = Space::Data;
                changed = true;
                std::cerr << "narmcc note: " << global.where.file << ':' << global.where.line
                          << ": const '" << global.name
                          << "' holds addresses known only at launch, so it goes to PSRAM\n";
            }
        }
    }

    // Global arrays are at least word aligned, as ARM GCC places them, so a
    // byte array (an #embed file, say) can be read as words.
    static uint32_t globalAlignment(const Global& global) {
        const uint32_t natural = global.type.alignment();
        return global.type.isArray() && natural < 4u ? 4u : natural;
    }

    void layoutGlobals() {
        assignGlobalSpaces();
        auto spaceIndex = [](Space space) { return static_cast<size_t>(space); };
        // Initialized bytes of each block. Read-only data has no bss: its
        // zero-initialized objects are stored as zeros.
        std::array<uint32_t, 3> initialized{};
        for (Global& global : program_.globals) {
            if (!global.inBss || global.space == Space::Ro) {
                uint32_t& next = initialized[spaceIndex(global.space)];
                next = alignUp(next, globalAlignment(global));
                global.arenaOffset = next;
                next += global.type.objectBytes();
            }
        }
        uint32_t& roBytes = initialized[spaceIndex(Space::Ro)];
        stringOffsets_.resize(program_.stringLiterals.size());
        for (size_t i = 0; i < program_.stringLiterals.size(); ++i) {
            stringOffsets_[i] = roBytes;
            roBytes += static_cast<uint32_t>(program_.stringLiterals[i].size()) + 1u;
        }
        std::set<std::string> addressTaken;
        for (const Global& global : program_.globals) {
            if (global.initKind == GlobalInitKind::FunctionAddress)
                addressTaken.insert(global.initSymbol);
            for (const std::string& symbol : global.initSymbols)
                if (!symbol.empty()) addressTaken.insert(symbol);
        }
        for (const Function& function : program_.functions)
            if (function.defined)
                collectFunctionPointers(function.body.get(), codeSection(function), addressTaken);
        if (codeSection(*findFunction("main")) != 0) addressTaken.insert("main");
        // Function pointer slots, for calls between code sections and for
        // function addresses taken in code.
        uint32_t& dataBytes = initialized[spaceIndex(Space::Data)];
        dataBytes = alignUp(dataBytes, 4u);
        for (const std::string& name : addressTaken) {
            const Function* function = findFunction(name);
            if (!function || !function->defined)
                throw CompileError("function pointer refers to undefined function '" + name + "'");
            functionPointerOffsets_[name] = dataBytes;
            dataBytes += 4u;
        }
        const uint32_t dataBssStart = alignUp(dataBytes, 8);
        const uint32_t fastBssStart = alignUp(initialized[spaceIndex(Space::Fast)], 8);
        uint32_t dataBssEnd = dataBssStart, fastBssEnd = fastBssStart;
        for (Global& global : program_.globals) {
            if (isRxPlacement(global.placement)) {
                global.rxSlot = alignUp(dataBssEnd, 4u);
                dataBssEnd = global.rxSlot + 4u;
                continue;
            }
            if (global.inBss && global.space != Space::Ro) {
                uint32_t& nextBss = global.space == Space::Fast ? fastBssEnd : dataBssEnd;
                nextBss = alignUp(nextBss, globalAlignment(global));
                global.arenaOffset = nextBss;
                nextBss += global.type.objectBytes();
            }
        }
        bssBytes_ = dataBssEnd - dataBssStart;
        fastBssBytes_ = fastBssEnd - fastBssStart;
        data_.assign(dataBssStart, 0);
        fastData_.assign(fastBssStart, 0);
        roData_.assign(alignUp(roBytes, 4u), 0);
        for (size_t i = 0; i < program_.stringLiterals.size(); ++i) {
            const std::string& literal = program_.stringLiterals[i];
            std::copy(literal.begin(), literal.end(), roData_.begin() + stringOffsets_[i]);
        }
    }

    // Code lengths are final only after both functions and compiler helpers
    // have been emitted. Keep the aligned reservations entirely off disk.
    void finishGlobals(NativeOutput& output) {
        for (Global& global : program_.globals) {
            if (!isRxPlacement(global.placement)) continue;
            const uint8_t section = globalSection(global);
            const unsigned index = section - kSectionCodeFlash;
            const size_t fileBytes = output.code[index].size();
            uint32_t& zeroBytes = output.codeZeroBytes[index];
            if (fileBytes > kMaxCodeBytes - zeroBytes)
                failAt(global.where, "NARM code exceeds 4 MiB");
            global.arenaOffset = alignUp(static_cast<uint32_t>(fileBytes) + zeroBytes, globalAlignment(global));
            const uint32_t bytes = global.type.objectBytes();
            if (bytes > kMaxCodeBytes - global.arenaOffset)
                failAt(global.where, "NARM code including RX reservations exceeds 4 MiB");
            zeroBytes = alignUp(global.arenaOffset + bytes, 4u) - static_cast<uint32_t>(fileBytes);
            relocations_.push_back({global.rxSlot, global.arenaOffset, kSectionData, section, kRelocAddress});
        }
        if (const char* map = std::getenv("NARMCC_MAP")) {
            if (FILE* f = std::fopen(map, "a")) {
                static const char* const spaceNames[] = {"data", "fdata", "rodata"};
                for (const Global& global : program_.globals) {
                    const char* section = isRxPlacement(global.placement)
                        ? codeSectionName(globalSection(global) - kSectionCodeFlash)
                        : spaceNames[static_cast<size_t>(global.space)];
                    std::fprintf(f, "%s %08x %s %u %s\n", section, unsigned(global.arenaOffset),
                                 global.name.c_str(), unsigned(global.type.objectBytes()),
                                 global.inBss ? "bss" : "init");
                }
                std::fclose(f);
            }
        }
        for (const auto& entry : functionPointerOffsets_) {
            addFunctionRelocation(entry.second, *findFunction(entry.first), kSectionData);
        }

        for (Global& global : program_.globals) {
            if (global.inBss) continue;
            const uint8_t patchSection = spaceSection(global.space);
            if (global.initKind == GlobalInitKind::Integer) {
                writeDataValue(global, global.arenaOffset, global.initValue, global.type.scalarBytes());
                continue;
            }
            if (global.initKind == GlobalInitKind::Aggregate) {
                if (!global.initSymbols.empty()) {
                    for (size_t i = 0; i < global.initSymbols.size(); ++i) {
                        if (global.initSymbols[i].empty()) continue;
                        const Function* target = findFunction(global.initSymbols[i]);
                        if (!target || !target->defined)
                            failAt(global.where, "function pointer initializer refers to an undefined function");
                        addFunctionRelocation(global.arenaOffset + static_cast<uint32_t>(i) * 4u,
                                              *target, patchSection);
                    }
                    continue;
                }
                NType element = global.type;
                while (element.isArray()) element = element.elementType();
                uint32_t elementBytes = element.objectBytes();
                for (size_t i = 0; i < global.initValues.size(); ++i)
                    writeDataValue(global, global.arenaOffset + static_cast<uint32_t>(i) * elementBytes,
                                   global.initValues[i], elementBytes);
                continue;
            }
            if (global.initKind == GlobalInitKind::FunctionAddress) {
                const Function* target = findFunction(global.initSymbol);
                if (!target || !target->defined)
                    failAt(global.where, "function pointer initializer refers to undefined function '" +
                           global.initSymbol + "'");
                addFunctionRelocation(global.arenaOffset, *target, patchSection);
                continue;
            }
            if (global.initKind == GlobalInitKind::ArrayAddress) {
                const Global* target = findGlobal(global.initSymbol);
                if (!target || !target->type.isArray())
                    failAt(global.where, "pointer initializer requires an array '" + global.initSymbol + "'");
                if (global.initValue > target->type.arrays.front())
                    failAt(global.where, "pointer initializer exceeds array '" + global.initSymbol + "'");
                const uint32_t offset = static_cast<uint32_t>(global.initValue) * target->type.elementType().objectBytes();
                relocations_.push_back({global.arenaOffset, target->arenaOffset + offset, patchSection,
                                        globalSection(*target), kRelocAddress});
                continue;
            }
            if (global.initKind == GlobalInitKind::DataAddress) {
                if (Global* target = findGlobal(global.initSymbol)) {
                    relocations_.push_back({global.arenaOffset, target->arenaOffset, patchSection,
                                            globalSection(*target), kRelocAddress});
                } else if (const Function* targetFunction = findFunction(global.initSymbol)) {
                    if (!targetFunction->defined)
                        failAt(global.where, "pointer initializer refers to undefined function '" + global.initSymbol + "'");
                    // The text addend is filled after code layout.
                    addFunctionRelocation(global.arenaOffset, *targetFunction, patchSection);
                } else {
                    failAt(global.where, "unknown symbol '" + global.initSymbol + "' in global initializer");
                }
            }
        }
    }

    struct FunctionRelocation { size_t relocationIndex; std::string functionName; };
    std::vector<FunctionRelocation> functionRelocations_;
    std::unordered_map<std::string, uint32_t> functionOffsets_;

    void layoutFunction(Function& function) {
        uint32_t next = 0;
        for (Parameter& param : function.params) {
            next = alignUp(next, param.type.alignment());
            param.frameOffset = next;
            next += param.type.objectBytes();
        }
        layoutStatement(function.body.get(), next);
        function.scratchBase = alignUp(next, 4);
        function.scratchSlots = statementScratchSlots(function.body.get());
        function.frameBytes = alignUp(function.scratchBase + function.scratchSlots * 8u, 8);
        if (function.frameBytes > 16u * 1024u)
            failAt(function.where, "native function frame exceeds 16 KiB");
    }

    void layoutStatement(Stmt* statement, uint32_t& next) {
        if (!statement) return;
        if (statement->kind == StmtKind::Declaration) {
            if (!statement->staticStorage) {
                next = alignUp(next, statement->declType.alignment());
                statement->frameOffset = next;
                next += statement->declType.objectBytes();
            }
        }
        for (auto& child : statement->statements) layoutStatement(child.get(), next);
        layoutStatement(statement->other.get(), next);
        layoutStatement(statement->body.get(), next);
    }

    uint32_t expressionScratchSlots(const Expr* expression, uint32_t depth = 0) const {
        if (!expression) return 0;
        uint32_t needed = 0;
        auto include = [&](const Expr* child, uint32_t childDepth) {
            needed = std::max(needed, expressionScratchSlots(child, childDepth));
        };
        switch (expression->kind) {
            case ExprKind::Constant:
            case ExprKind::StringLiteral:
            case ExprKind::Variable:
            case ExprKind::Sizeof:
                return 0;
            case ExprKind::Unary:
            case ExprKind::Cast:
                include(expression->lhs.get(), depth + 1u);
                return needed;
            case ExprKind::IncDec:
                needed = depth + 2u;
                include(expression->lhs.get(), depth + 1u);
                return needed;
            case ExprKind::Index:
                needed = depth + 1u;
                include(expression->lhs.get(), depth + 1u);
                include(expression->rhs.get(), depth + 2u);
                return needed;
            case ExprKind::Member:
                include(expression->lhs.get(), depth + 1u);
                return needed;
            case ExprKind::Binary:
                needed = depth + 1u;
                include(expression->lhs.get(), depth + 1u);
                include(expression->rhs.get(), depth + 2u);
                return needed;
            case ExprKind::Conditional:
                include(expression->lhs.get(), depth + 1u);
                include(expression->rhs.get(), depth + 1u);
                include(expression->third.get(), depth + 1u);
                return needed;
            case ExprKind::Assign:
                needed = depth + 2u;
                include(expression->lhs.get(), depth + 1u);
                include(expression->rhs.get(), depth + 3u);
                return needed;
            case ExprKind::Call:
                needed = depth + 1u + std::max<uint32_t>(8u, static_cast<uint32_t>(expression->args.size()));
                include(expression->lhs.get(), depth + 1u);
                for (size_t i = 0; i < expression->args.size(); ++i)
                    include(expression->args[i].get(), depth + 9u + static_cast<uint32_t>(i));
                return needed;
        }
        return needed;
    }

    uint32_t statementScratchSlots(const Stmt* statement) const {
        if (!statement) return 0;
        uint32_t needed = 0;
        needed = std::max(needed, expressionScratchSlots(statement->init.get()));
        needed = std::max(needed, expressionScratchSlots(statement->expr.get()));
        needed = std::max(needed, expressionScratchSlots(statement->expr2.get()));
        needed = std::max(needed, expressionScratchSlots(statement->expr3.get()));
        for (const AggregateInitializer& initializer : statement->aggregateInitializers)
            needed = std::max(needed, expressionScratchSlots(initializer.value.get()));
        if (statement->kind == StmtKind::Switch) needed = std::max<uint32_t>(needed, 1u);
        for (const auto& child : statement->statements)
            needed = std::max(needed, statementScratchSlots(child.get()));
        needed = std::max(needed, statementScratchSlots(statement->body.get()));
        needed = std::max(needed, statementScratchSlots(statement->other.get()));
        return needed;
    }

    void emitEntry() {
        out_.label("narm_entry");
        out_.pushR4Lr();
        emitSafepoint();
        const Function* main = findFunction("main");
        if (codeSection(*main) != 0) {
            loadFunctionPointer(4, *main);
            out_.blx(4);
        } else {
            out_.call(functionLabel("main"));
        }
        if (main->returnType.isVoid()) out_.movImm(0, 0);
        out_.popR4Pc();
    }

    void emitFunction(Function& function) {
        if (irTryEmitFunction(function)) return;
        function_ = &function;
        scopes_.clear();
        breakLabels_.clear();
        continueLabels_.clear();
        switchLabels_.clear();
        allocateFunctionRegisters(function);
        epilogueLabel_ = newLabel("return_" + function.name);
        functionOffsets_[function.name] = out_.offset();
        if (const char* map = std::getenv("NARMCC_MAP")) {
            if (FILE* f = std::fopen(map, "a")) { std::fprintf(f, "%s %08x %s\n", codeSectionName(emittingSection_), unsigned(out_.offset()), function.name.c_str()); std::fclose(f); }
        }
        out_.label(functionLabel(function.name));
        out_.pushR4R5R7Lr();
        if(extraCoreUsed_)out_.saveExtraCore();
        out_.saveLocalRegisters(fpLocalWords_);
        out_.adjustSp(function.frameBytes, true);
        out_.movReg(7, 13);

        pushScope();
        if (!function.params.empty()) out_.pushR0ToR3();
        unsigned parameterWord=0;
        for (const Parameter& param:function.params) {
            VariableLocation location{param.type,false,param.frameOffset};
            declareLocal(param.name,location,param.where);
            if(param.type.isWide())parameterWord=(parameterWord+1u)&~1u;
            auto loadIncoming=[&](unsigned reg,unsigned word) {
                if(word<4u){out_.movReg(2,13);out_.load(reg,2,word*4u);}
                else loadFrame(reg,function.frameBytes+16u+localSaveBytes_+(word-4u)*4u);
            };
            loadIncoming(0,parameterWord);
            if(param.type.isWide())loadIncoming(1,parameterWord+1u);
            storeVariable(location);parameterWord+=param.type.isWide()?2u:1u;
        }
        if (!function.params.empty()) out_.adjustSp(16u, false);
        emitSafepoint();
        emitStatement(function.body.get());
        out_.movImm(0, 0);
        out_.label(epilogueLabel_);
        out_.adjustSp(function.frameBytes, false);
        out_.saveLocalRegisters(fpLocalWords_,true);
        if(extraCoreUsed_)out_.saveExtraCore(true);
        out_.popR4R5R7Pc();
        popScope();
        function_ = nullptr;

    }

    void pushScope() { scopes_.emplace_back(); }
    void popScope() { scopes_.pop_back(); }

    void declareLocal(const std::string& name, const VariableLocation& location, const Token& where) {
        auto& scope = scopes_.back();
        if (!scope.emplace(name, location).second) failAt(where, "duplicate local '" + name + "'");
    }

    bool tryLookupVariable(const std::string& name, VariableLocation& location) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto found = it->find(name);
            if (found != it->end()) {
                location = found->second;
                return true;
            }
        }
        if (Global* global = findGlobal(name)) {
            location = globalLocation(*global);
            return true;
        }
        return false;
    }

    VariableLocation lookupVariable(const Expr& expression) {
        VariableLocation location;
        if (tryLookupVariable(expression.text, location)) return location;
        failAt(expression.where, "unknown variable '" + expression.text + "'");
    }

    NType functionPointerType(const Function& function) const {
        NType type = function.returnType;
        ++type.pointers;
        type.function = std::make_shared<FunctionSignature>();
        type.function->returnType = function.returnType;
        for (const Parameter& parameter : function.params)
            type.function->params.push_back(parameter.type);
        type.function->variadic = function.variadic;
        return type;
    }

    void loadFunctionPointer(unsigned dst, const Function& function) {
        auto found = functionPointerOffsets_.find(function.name);
        if (found == functionPointerOffsets_.end())
            failAt(function.where, "internal error: function address has no GOT slot");
        loadGlobal(dst, found->second);
    }

    NType loadFunctionAddress(const Function& function) {
        loadFunctionPointer(0, function);
        return functionPointerType(function);
    }

    uint32_t spillOffset(unsigned depth) const {
        uint32_t offset = function_->scratchBase + depth * 8u;
        if (offset + 4u > function_->frameBytes)
            failAt(function_->where, "expression requires more than 128 native scratch values");
        return offset;
    }

    void loadFrame(unsigned dst, uint32_t offset) {
        if (offset <= 124u && !(offset & 3u)) out_.load(dst, 7, offset);
        else if (offset <= 4095u) out_.memoryImm12(ThumbEmitter::kLdrW, dst, 7, offset);
        else {
            out_.movReg(2, 7);
            out_.movImm(3, offset);
            out_.add(2, 2, 3);
            out_.load(dst, 2);
        }
    }

    void storeFrame(unsigned src, uint32_t offset) {
        if (offset <= 124u && !(offset & 3u)) out_.store(src, 7, offset);
        else if (offset <= 4095u) out_.memoryImm12(ThumbEmitter::kStrW, src, 7, offset);
        else {
            out_.movReg(2, 7);
            out_.movImm(3, offset);
            out_.add(2, 2, 3);
            out_.store(src, 2);
        }
    }

    // A named scalar in the frame or arena, reachable by one imm12 access.
    bool directScalar(const VariableLocation& location, unsigned& base) const {
        if (registerHome(location)) return false;
        const NType& type = location.type;
        if (type.isArray() || type.isWide() || type.bitWidth) return false;
        if (!type.isPointer() && (type.base == BaseType::Struct || type.base == BaseType::Union)) return false;
        const uint32_t bytes = type.scalarBytes();
        if (bytes != 1u && bytes != 2u && bytes != 4u) return false;
        if (location.offset > 4095u || (location.offset & (bytes - 1u))) return false;
        base = location.global ? location.base : 7u;
        return true;
    }

    void loadDirect(unsigned dst, unsigned base, const VariableLocation& location) {
        const NType& type = location.type;
        switch (type.scalarBytes()) {
            case 1:
                out_.memoryImm12(type.base == BaseType::I8 && !type.isPointer() ? ThumbEmitter::kLdrsbW
                                                                                 : ThumbEmitter::kLdrbW,
                                 dst, base, location.offset);
                return;
            case 2:
                out_.memoryImm12(type.base == BaseType::I16 && !type.isPointer() ? ThumbEmitter::kLdrshW
                                                                                  : ThumbEmitter::kLdrhW,
                                 dst, base, location.offset);
                return;
            default:
                if (base == 7u && location.offset <= 124u && dst < 8u) out_.load(dst, 7, location.offset);
                else out_.memoryImm12(ThumbEmitter::kLdrW, dst, base, location.offset);
        }
    }

    void storeDirect(unsigned src, unsigned base, const VariableLocation& location) {
        switch (location.type.scalarBytes()) {
            case 1: out_.memoryImm12(ThumbEmitter::kStrbW, src, base, location.offset); return;
            case 2: out_.memoryImm12(ThumbEmitter::kStrhW, src, base, location.offset); return;
            default:
                if (base == 7u && location.offset <= 124u && src < 8u) out_.store(src, 7, location.offset);
                else out_.memoryImm12(ThumbEmitter::kStrW, src, base, location.offset);
        }
    }

    void addressFrame(unsigned dst, uint32_t offset) {
        out_.movReg(dst, 7);
        if (offset) {
            unsigned temp = dst == 3 ? 2 : 3;
            out_.movImm(temp, offset);
            out_.add(dst, dst, temp);
        }
    }

    void loadGlobal(unsigned dst, uint32_t offset) {
        out_.movReg(2, 9);
        if (offset <= 124u) out_.load(dst, 2, offset);
        else {
            out_.movImm(3, offset);
            out_.add(2, 2, 3);
            out_.load(dst, 2);
        }
    }

    void storeGlobal(unsigned src, uint32_t offset) {
        out_.movReg(2, 9);
        if (offset <= 124u) out_.store(src, 2, offset);
        else {
            out_.movImm(3, offset);
            out_.add(2, 2, 3);
            out_.store(src, 2);
        }
    }

    void addressGlobal(unsigned dst, uint32_t offset, unsigned base = 9) {
        out_.movReg(dst, base);
        if (offset) {
            unsigned temp = dst == 3 ? 2 : 3;
            out_.movImm(temp, offset);
            out_.add(dst, dst, temp);
        }
    }

    void loadAt(unsigned dst, unsigned address, const NType& type) {
        if (type.isArray())
            throw CompileError("internal error: attempted to load an array value");
        switch (type.scalarBytes()) {
            case 8:
                if (!type.isWide() || dst!=0u) throw CompileError("invalid wide scalar load");
                out_.movReg(2,address);out_.load(0,2);out_.load(1,2,4);
                if(type.bitWidth) emitWideBitfieldExtract(type);
                return;
            case 1:
                if (type.bitWidth) out_.loadByte(dst, address);
                else if (type.base == BaseType::I8 && !type.isPointer()) out_.loadSignedByte(dst, address);
                else out_.loadByte(dst, address);
                break;
            case 2:
                if (type.bitWidth) out_.loadHalf(dst, address);
                else if (type.base == BaseType::I16 && !type.isPointer()) out_.loadSignedHalf(dst, address);
                else out_.loadHalf(dst, address);
                break;
            case 4: out_.load(dst, address); break;
            default: throw CompileError("internal error: invalid scalar load width");
        }
        if (type.bitWidth && (type.bitWidth != type.scalarBytes() * 8u || type.bitOffset != 0u))
            out_.bitfieldExtract(dst, dst, type.bitOffset, type.bitWidth, !type.isUnsigned());
    }

    void storeAt(unsigned src, unsigned address, const NType& type) {
        if (type.isArray())
            throw CompileError("internal error: attempted to store an array value");
        if (type.bitWidth) {
            if(type.isWide()){emitWideBitfieldStore(address,type);return;}
            unsigned old = 0;
            while (old == src || old == address) ++old;
            switch (type.scalarBytes()) {
                case 1: out_.loadByte(old, address); break;
                case 2: out_.loadHalf(old, address); break;
                case 4: out_.load(old, address); break;
                default: throw CompileError("internal error: invalid bit-field storage width");
            }
            out_.bitfieldInsert(old, src, type.bitOffset, type.bitWidth);
            switch (type.scalarBytes()) {
                case 1: out_.storeByte(old, address); return;
                case 2: out_.storeHalf(old, address); return;
                case 4: out_.store(old, address); return;
            }
        }
        switch (type.scalarBytes()) {
            case 8:
                if (!type.isWide() || src!=0u) throw CompileError("invalid wide scalar store");
                out_.store(0,address);out_.store(1,address,4);return;
            case 1: out_.storeByte(src, address); return;
            case 2: out_.storeHalf(src, address); return;
            case 4: out_.store(src, address); return;
        }
        throw CompileError("internal error: invalid scalar store width");
    }

    void addressVariable(const VariableLocation& location, unsigned dst = 0) {
        if(registerHome(location))throw CompileError("internal error: address of a register-allocated object");
        if (location.rx) loadGlobal(dst, location.offset);
        else if (location.global) addressGlobal(dst, location.offset, location.base);
        else addressFrame(dst, location.offset);
    }

    void loadVariable(const VariableLocation& location) {
        if(const RegisterHome* home=registerHome(location)){loadRegisterHome(*home);return;}
        unsigned base = 0;
        if (directScalar(location, base)) { loadDirect(0, base, location); return; }
        addressVariable(location, 2);
        loadAt(0, 2, location.type);
    }

    void storeVariable(const VariableLocation& location) {
        if(const RegisterHome* home=registerHome(location)){storeRegisterHome(*home);return;}
        unsigned base = 0;
        if (directScalar(location, base)) { storeDirect(0, base, location); return; }
        if(location.type.isWide()) {
            addressVariable(location,2);storeAt(0,2,location.type);return;
        }
        out_.movReg(1, 0);
        addressVariable(location, 2);
        storeAt(1, 2, location.type);
        out_.movReg(0, 1);
    }

    void emitSafepoint() {
        if (preemptiveTarget) { apiMinor_ = std::max<uint16_t>(apiMinor_, 20); return; }
        imports_.insert({0, 1});
        std::string done = newLabel("safepoint_done");
        out_.movReg(2, 10);
        out_.load(2, 2, 40);
        out_.cmpImm(2, 0);
        out_.branchIf(0, done);
        out_.load(1, 2, 0);
        out_.cmpImm(1, 0);
        out_.branchIf(0, done);
        out_.movReg(4, 10);
        out_.load(4, 4, 8);
        out_.load(4, 4, 20);
        out_.movReg(0, 10);
        out_.movImm(1, 0);
        out_.blx(4);
        out_.label(done);
    }

    void emitStatement(Stmt* statement) {
        if (!statement) return;
        switch (statement->kind) {
            case StmtKind::Empty: return;
            case StmtKind::Block:
                pushScope();
                for (auto& child : statement->statements) emitStatement(child.get());
                popScope();
                return;
            case StmtKind::DeclarationList:
                for (auto& child : statement->statements) emitStatement(child.get());
                return;
            case StmtKind::Declaration: {
                VariableLocation location{statement->declType, false, statement->frameOffset};
                if (statement->staticStorage) {
                    Global* global = findGlobal(statement->staticSymbol);
                    if (!global) throw CompileError("internal error: missing static-local storage");
                    location = globalLocation(*global);
                    location.type = statement->declType;
                }
                declareLocal(statement->name, location, statement->where);
                if (statement->staticStorage) return;
                if (!statement->aggregateInitializers.empty() ||
                    (statement->hasAggregateInit &&
                     (statement->declType.base == BaseType::Struct || statement->declType.base == BaseType::Union))) {
                    out_.movImm(1, 0);
                    for (uint32_t offset = 0; offset < statement->declType.objectBytes(); ++offset) {
                        addressVariable(location, 2);
                        if (offset) {
                            out_.movImm(3, offset);
                            out_.add(2, 2, 3);
                        }
                        out_.storeByte(1, 2);
                    }
                    for (AggregateInitializer& initializer : statement->aggregateInitializers) {
                        NType source = emitExpression(initializer.value.get(), 0);
                        convertValue(source, initializer.type, initializer.value->where);
                        if(!initializer.type.isWide())out_.movReg(1,0);
                        addressVariable(location, 2);
                        if (initializer.offset) {
                            out_.movImm(3, initializer.offset);
                            out_.add(2, 2, 3);
                        }
                        storeAt(initializer.type.isWide()?0u:1u,2,initializer.type);
                    }
                    return;
                }
                if (statement->declType.isArray()) {
                    if (statement->hasAggregateInit) {
                        if (!statement->initSymbols.empty()) {
                            for (size_t i = 0; i < statement->initSymbols.size(); ++i) {
                                if (statement->initSymbols[i].empty()) out_.movImm(1, 0);
                                else {
                                    Function* target = findFunction(statement->initSymbols[i]);
                                    if (!target || !target->defined)
                                        failAt(statement->where, "local function-pointer initializer refers to an undefined function");
                                    loadFunctionAddress(*target);
                                    out_.movReg(1, 0);
                                }
                                addressVariable(location, 2);
                                uint32_t offset = static_cast<uint32_t>(i) * 4u;
                                if (offset) {
                                    out_.movImm(3, offset);
                                    out_.add(2, 2, 3);
                                }
                                out_.store(1, 2);
                            }
                            return;
                        }
                        NType element = statement->declType;
                        while (element.isArray()) element = element.elementType();
                        uint32_t elementBytes = element.objectBytes();
                        for (size_t i = 0; i < statement->initValues.size(); ++i) {
                            if(element.isWide()){out_.movImm(0,(uint32_t)statement->initValues[i]);out_.movImm(1,(uint32_t)(statement->initValues[i]>>32));}
                            else out_.movImm(1,(uint32_t)statement->initValues[i]);
                            addressVariable(location, 2);
                            uint32_t offset = static_cast<uint32_t>(i) * elementBytes;
                            if (offset) {
                                out_.movImm(3, offset);
                                out_.add(2, 2, 3);
                            }
                            storeAt(element.isWide()?0u:1u,2,element);
                        }
                    }
                    return;
                }
                if (!statement->init) return;
                emitConvertedExpression(statement->init.get(),statement->declType,0);
                storeVariable(location);
                return;
            }
            case StmtKind::Expression:
                emitExpression(statement->expr.get(), 0);
                return;
            case StmtKind::Switch:
                emitSwitch(statement);
                return;
            case StmtKind::Case:
            case StmtKind::Default: {
                if (switchLabels_.empty()) failAt(statement->where, "case/default used outside a switch");
                auto found = switchLabels_.back().find(statement);
                if (found == switchLabels_.back().end())
                    throw CompileError("internal error: missing switch label");
                out_.label(found->second);
                emitStatement(statement->body.get());
                return;
            }
            case StmtKind::Goto:
                emitSafepoint();
                out_.branch(userLabel(statement->name));
                return;
            case StmtKind::Label:
                out_.label(userLabel(statement->name));
                emitStatement(statement->body.get());
                return;
            case StmtKind::Return:
                if (statement->expr) {
                    if(function_->returnType.isVoid())failAt(statement->where,"void function cannot return a value");
                    emitConvertedExpression(statement->expr.get(),function_->returnType,0);
                } else {
                    if (!function_->returnType.isVoid()) out_.movImm(0, 0);
                }
                out_.branch(epilogueLabel_);
                return;
            case StmtKind::If: emitIf(statement); return;
            case StmtKind::While: emitWhile(statement); return;
            case StmtKind::DoWhile: emitDoWhile(statement); return;
            case StmtKind::For: emitFor(statement); return;
            case StmtKind::Break:
                if (breakLabels_.empty()) failAt(statement->where, "break used outside a loop or switch");
                out_.branch(breakLabels_.back());
                return;
            case StmtKind::Continue:
                if (continueLabels_.empty()) failAt(statement->where, "continue used outside a loop");
                out_.branch(continueLabels_.back());
                return;
        }
    }

    void branchIfZero(Expr* expression, const std::string& target) {
        emitConditionBranch(expression, false, target, 0);
    }

    static bool isComparisonOperator(const std::string& op) {
        return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
    }

    void emitConditionBranch(Expr* expression, bool branchOnTrue, const std::string& target,
                             unsigned depth) {
        if (expression->kind == ExprKind::Unary && expression->text == "!") {
            emitConditionBranch(expression->lhs.get(), !branchOnTrue, target, depth + 1);
            return;
        }
        if (expression->kind == ExprKind::Binary && expression->text == "&&") {
            if (!branchOnTrue) {
                emitConditionBranch(expression->lhs.get(), false, target, depth + 1);
                emitConditionBranch(expression->rhs.get(), false, target, depth + 1);
            } else {
                std::string done = newLabel("and_short");
                emitConditionBranch(expression->lhs.get(), false, done, depth + 1);
                emitConditionBranch(expression->rhs.get(), true, target, depth + 1);
                out_.label(done);
            }
            return;
        }
        if (expression->kind == ExprKind::Binary && expression->text == "||") {
            if (branchOnTrue) {
                emitConditionBranch(expression->lhs.get(), true, target, depth + 1);
                emitConditionBranch(expression->rhs.get(), true, target, depth + 1);
            } else {
                std::string done = newLabel("or_short");
                emitConditionBranch(expression->lhs.get(), true, done, depth + 1);
                emitConditionBranch(expression->rhs.get(), false, target, depth + 1);
                out_.label(done);
            }
            return;
        }
        if (expression->kind == ExprKind::Binary && isComparisonOperator(expression->text)) {
            if(inferExpressionType(expression->lhs.get()).isWide() || inferExpressionType(expression->rhs.get()).isWide()) {
                emitWideBinary(expression,depth);out_.cmpImm(0,0);
                out_.branchIf(branchOnTrue?1u:0u,target);return;
            }
            if (emitFloatComparison(expression, depth)) {
                unsigned condition = floatComparisonCondition(expression->text);
                out_.branchIf(branchOnTrue ? condition : (condition ^ 1u), target);
                return;
            }
            if (optimizationLevel_ >= 1 && expression->rhs &&
                expression->rhs->kind == ExprKind::Constant &&
                !expression->rhs->type.isFloat() &&
                expression->rhs->value <= 255u) {
                NType lhsType = inferExpressionType(expression->lhs.get());
                if (!lhsType.isFloat() && !lhsType.isPointer()) {
                    emitExpression(expression->lhs.get(), depth + 1);
                    out_.cmpImm(0, (uint8_t)expression->rhs->value);
                    unsigned condition = comparisonCondition(
                        expression->text,
                        lhsType.isUnsigned() || expression->rhs->type.isUnsigned());
                    out_.branchIf(branchOnTrue ? condition : (condition ^ 1u), target);
                    return;
                }
            }
            NType lhsType = emitExpression(expression->lhs.get(), depth + 1);
            storeFrame(0, spillOffset(depth));
            NType rhsType = emitExpression(expression->rhs.get(), depth + 2);
            out_.movReg(1, 0);
            loadFrame(0, spillOffset(depth));
            unsigned condition;
            if (lhsType.isFloat() || rhsType.isFloat()) {
                usesFpu_ = true;
                if (lhsType.isPointer() || rhsType.isPointer())
                    failAt(expression->where, "cannot compare floating-point and pointer operands");
                out_.vmovS0FromR0();
                if (!lhsType.isFloat()) {
                    if (lhsType.isUnsigned()) out_.vcvtS0F32FromU32();
                    else out_.vcvtS0F32FromS32();
                }
                out_.vmovS1FromR1();
                if (!rhsType.isFloat()) {
                    if (rhsType.isUnsigned()) out_.vcvtS1F32FromU32();
                    else out_.vcvtS1F32FromS32();
                }
                out_.vcmpF32();
                out_.vmrsFlags();
                condition = floatComparisonCondition(expression->text);
            } else {
                out_.cmpReg(0, 1);
                condition = comparisonCondition(expression->text,
                                                lhsType.isUnsigned() || rhsType.isUnsigned());
            }
            out_.branchIf(branchOnTrue ? condition : (condition ^ 1u), target);
            return;
        }
        NType type = emitExpression(expression, depth + 1);
        compareWithZero(type);
        out_.branchIf(branchOnTrue ? 1u : 0u, target);
    }

    void compareWithZero(const NType& type) {
        if(type.isWide()) {
            out_.movReg(2,1);if(type.isFloat()){out_.lslImm(2,2,1);out_.lsrImm(2,2,1);}
            out_.bitOr(2,0);out_.cmpImm(2,0);return;
        }
        if (type.isFloat()) {
            usesFpu_ = true;
            out_.vmovS0FromR0();
            out_.vcmpF32Zero();
            out_.vmrsFlags();
        } else out_.cmpImm(0, 0);
    }

    void emitIf(Stmt* statement) {
        std::string otherwise = newLabel("else");
        std::string done = newLabel("endif");
        branchIfZero(statement->expr.get(), otherwise);
        emitStatement(statement->body.get());
        out_.branch(done);
        out_.label(otherwise);
        emitStatement(statement->other.get());
        out_.label(done);
    }

    void emitWhile(Stmt* statement) {
        std::string test = newLabel("while_test");
        std::string backedge = newLabel("while_continue");
        std::string done = newLabel("while_done");
        out_.label(test);
        branchIfZero(statement->expr.get(), done);
        continueLabels_.push_back(backedge);
        breakLabels_.push_back(done);
        emitStatement(statement->body.get());
        breakLabels_.pop_back();
        continueLabels_.pop_back();
        out_.label(backedge);
        emitSafepoint();
        out_.branch(test);
        out_.label(done);
    }

    void emitDoWhile(Stmt* statement) {
        std::string body = newLabel("do_body");
        std::string test = newLabel("do_test");
        std::string done = newLabel("do_done");
        out_.label(body);
        continueLabels_.push_back(test);
        breakLabels_.push_back(done);
        emitStatement(statement->body.get());
        breakLabels_.pop_back();
        continueLabels_.pop_back();
        out_.label(test);
        emitSafepoint();
        emitConditionBranch(statement->expr.get(), true, body, 0);
        out_.label(done);
    }

    void emitFor(Stmt* statement) {
        pushScope();
        if (statement->other) emitStatement(statement->other.get());
        else if (statement->expr) emitExpression(statement->expr.get(), 0);
        std::string test = newLabel("for_test");
        std::string step = newLabel("for_step");
        std::string done = newLabel("for_done");
        out_.label(test);
        if (statement->expr2) branchIfZero(statement->expr2.get(), done);
        continueLabels_.push_back(step);
        breakLabels_.push_back(done);
        emitStatement(statement->body.get());
        breakLabels_.pop_back();
        continueLabels_.pop_back();
        out_.label(step);
        if (statement->expr3) emitExpression(statement->expr3.get(), 0);
        emitSafepoint();
        out_.branch(test);
        out_.label(done);
        popScope();
    }

    void collectSwitchLabels(Stmt* statement, std::vector<Stmt*>& cases, Stmt*& defaultCase,bool wide) {
        if (!statement) return;
        if (statement->kind == StmtKind::Switch) return;
        if (statement->kind == StmtKind::Case) {
            if(!wide)statement->caseValue=static_cast<uint32_t>(statement->caseValue);
            for (Stmt* old : cases)
                if (old->caseValue == statement->caseValue)
                    failAt(statement->where, "duplicate case value");
            cases.push_back(statement);
        } else if (statement->kind == StmtKind::Default) {
            if (defaultCase) failAt(statement->where, "duplicate default label");
            defaultCase = statement;
        }
        for (auto& child : statement->statements) collectSwitchLabels(child.get(), cases, defaultCase,wide);
        collectSwitchLabels(statement->body.get(), cases, defaultCase,wide);
        collectSwitchLabels(statement->other.get(), cases, defaultCase,wide);
    }

    void emitSwitch(Stmt* statement) {
        NType selector = emitExpression(statement->expr.get(), 0);
        if (selector.isPointer() || selector.isFloat() || selector.isArray())
            failAt(statement->where, "switch selector must be an integer");
        if(selector.isWide())storePairFrame(spillOffset(0));
        else storeFrame(0, spillOffset(0));

        std::vector<Stmt*> cases;
        Stmt* defaultCase = nullptr;
        collectSwitchLabels(statement->body.get(), cases, defaultCase,selector.isWide());
        std::unordered_map<const Stmt*, std::string> labels;
        for (Stmt* item : cases) labels.emplace(item, newLabel("case"));
        if (defaultCase) labels.emplace(defaultCase, newLabel("default"));
        std::string done = newLabel("switch_done");

        for (Stmt* item : cases) {
            if(selector.isWide()) {
                loadPairFrame(spillOffset(0));out_.movImm(2,(uint32_t)item->caseValue);out_.movImm(3,(uint32_t)(item->caseValue>>32));
                emitWideOperation("==",selector,statement->where);out_.cmpImm(0,0);out_.branchIf(1,labels.at(item));
            } else {
                loadFrame(0,spillOffset(0));out_.movImm(1,(uint32_t)item->caseValue);out_.cmpReg(0,1);out_.branchIf(0,labels.at(item));
            }
        }
        out_.branch(defaultCase ? labels.at(defaultCase) : done);

        switchLabels_.push_back(std::move(labels));
        breakLabels_.push_back(done);
        emitStatement(statement->body.get());
        breakLabels_.pop_back();
        switchLabels_.pop_back();
        out_.label(done);
    }

    // True only when integer evaluation cannot call, write, branch, or use
    // s0/s1 itself. This also checks address/index subexpressions, so a cast
    // from a float inside an array index cannot clobber a live FP temporary.
    bool pureIntegerTree(Expr* expression) {
        if (!expression) return true;
        if (expression->kind == ExprKind::Call || expression->kind == ExprKind::Assign ||
            expression->kind == ExprKind::IncDec || expression->kind == ExprKind::Conditional)
            return false;
        if (inferExpressionType(expression).isFloat() || inferExpressionType(expression).isWide()) return false;
        return pureIntegerTree(expression->lhs.get()) && pureIntegerTree(expression->rhs.get()) &&
               pureIntegerTree(expression->third.get());
    }

    unsigned floatTreeRegisters(Expr* expression) {
        if (!expression) return 0;
        NType type = inferExpressionType(expression);
        if(type.isWide())return 0;
        if (!type.isFloat()) {
            if (type.isPointer() || type.isArray() || type.isVoid() || type.function ||
                type.base == BaseType::Struct || type.base == BaseType::Union) return 0;
            return pureIntegerTree(expression) ? 1u : 0u;
        }
        if (expression->kind == ExprKind::Binary) {
            const std::string& op = expression->text;
            if (op != "+" && op != "-" && op != "*" && op != "/") return 0;
            unsigned lhs = floatTreeRegisters(expression->lhs.get());
            unsigned rhs = floatTreeRegisters(expression->rhs.get());
            return lhs && rhs ? std::max(lhs, 1u + rhs) : 0u;
        }
        if (expression->kind == ExprKind::Cast ||
            (expression->kind == ExprKind::Unary && (expression->text == "+" || expression->text == "-")))
            return floatTreeRegisters(expression->lhs.get());
        if (expression->kind == ExprKind::Constant || expression->kind == ExprKind::Variable) return 1;
        if (expression->kind == ExprKind::Index || expression->kind == ExprKind::Member ||
            (expression->kind == ExprKind::Unary && expression->text == "*"))
            return pureIntegerTree(expression->lhs.get()) && pureIntegerTree(expression->rhs.get()) ? 1u : 0u;
        return 0;
    }

    void emitFloatTree(Expr* expression, unsigned reg, unsigned depth) {
        usesFpu_ = true;
        NType type = inferExpressionType(expression);
        if (expression->kind == ExprKind::Constant && !type.isPointer() && !type.isWide() &&
            (type.isFloat32() || !type.isFloat())) {
            // Known at compile time: an integer operand is converted here, not by VCVT.
            uint32_t bits = static_cast<uint32_t>(expression->value);
            if (!type.isFloat()) {
                const float value = type.isUnsigned() ? static_cast<float>(static_cast<uint32_t>(expression->value))
                                                      : static_cast<float>(static_cast<int32_t>(expression->value));
                std::memcpy(&bits, &value, sizeof bits);
            }
            if (!out_.floatImmediate(reg, bits)) { out_.movImm(0, bits); out_.floatFromCore(reg, 0); }
            return;
        }
        if (!type.isFloat()) {
            emitExpression(expression, depth);
            out_.floatFromCore(reg, 0);
            out_.floatFromInteger(reg, type.isUnsigned());
        } else if (expression->kind == ExprKind::Binary) {
            emitFloatTree(expression->lhs.get(), reg, depth + 1u);
            emitFloatTree(expression->rhs.get(), reg + 1u, depth + 2u);
            out_.floatBinary(expression->text, reg, reg, reg + 1u);
        } else if (expression->kind == ExprKind::Cast ||
                   (expression->kind == ExprKind::Unary && (expression->text == "+" || expression->text == "-"))) {
            emitFloatTree(expression->lhs.get(), reg, depth + 1u);
            if (expression->kind == ExprKind::Unary && expression->text == "-") out_.floatUnary(reg, false);
        } else if (expression->kind == ExprKind::Constant) {
            if (!out_.floatImmediate(reg, static_cast<uint32_t>(expression->value))) {
                out_.movImm(0, expression->value);
                out_.floatFromCore(reg, 0);
            }
        } else if (expression->kind == ExprKind::Variable) {
            VariableLocation location = lookupVariable(*expression);
            if(const RegisterHome* home=registerHome(location)) {
                if(home->fp)out_.floatMove(reg,home->reg);
                else{out_.movReg(0,home->reg);out_.floatFromCore(reg,0);}
                return;
            }
            if (!(location.offset & 3u) && location.offset <= 1020u)
                out_.floatLoad(reg, location.global ? 9u : 7u, location.offset);
            else {
                addressVariable(location);
                out_.floatLoad(reg, 0);
            }
        } else {
            uint32_t offset = 0;
            emitAddress(expression, depth, &offset);
            if (!(offset & 3u) && offset <= 1020u) out_.floatLoad(reg, 0, offset);
            else { materializeOffset(0, offset); out_.floatLoad(reg, 0); }
        }
    }

    bool emitFloatComparison(Expr* expression, unsigned depth) {
        if (optimizationLevel_ < 1) return false;
        if (!inferExpressionType(expression->lhs.get()).isFloat() &&
            !inferExpressionType(expression->rhs.get()).isFloat()) return false;
        unsigned lhs = floatTreeRegisters(expression->lhs.get());
        unsigned rhs = floatTreeRegisters(expression->rhs.get());
        if (!lhs || !rhs || std::max(lhs, 1u + rhs) > 16u) return false;
        emitFloatTree(expression->lhs.get(), 0, depth + 1u);
        emitFloatTree(expression->rhs.get(), 1, depth + 2u);
        out_.floatCompare(0, 1);
        out_.vmrsFlags();
        return true;
    }

    NType emitExpression(Expr* expression, unsigned depth) {
        if (!expression) return {};
        if (optimizationLevel_ >= 1 && inferExpressionType(expression).isFloat32()) {
            unsigned registers = floatTreeRegisters(expression);
            if (registers && registers <= 16u) {
                emitFloatTree(expression, 0, depth);
                out_.floatToCore(0, 0);
                return {BaseType::F32, 0};
            }
        }
        switch (expression->kind) {
            case ExprKind::Constant:
                out_.movImm(0, static_cast<uint32_t>(expression->value));
                if(expression->type.isWide())out_.movImm(1,static_cast<uint32_t>(expression->value>>32));
                return expression->type;
            case ExprKind::StringLiteral:
                if (expression->value >= stringOffsets_.size())
                    throw CompileError("internal error: missing string literal layout");
                addressGlobal(0, stringOffsets_[expression->value], 8);
                return expression->type.decayed();
            case ExprKind::Variable: {
                VariableLocation location;
                if (!tryLookupVariable(expression->text, location)) {
                    if (Function* function = findFunction(expression->text))
                        return loadFunctionAddress(*function);
                    failAt(expression->where, "unknown variable or function '" + expression->text + "'");
                }
                if (location.type.isArray()) {
                    addressVariable(location);
                    return location.type.decayed();
                }
                loadVariable(location);
                return location.type;
            }
            case ExprKind::Unary: return emitUnary(expression, depth);
            case ExprKind::Binary: return emitBinary(expression, depth);
            case ExprKind::Conditional: return emitConditional(expression, depth);
            case ExprKind::Assign: return emitAssignment(expression, depth);
            case ExprKind::Call: return emitCall(expression, depth);
            case ExprKind::Index:
            case ExprKind::Member: {
                uint32_t offset = 0;
                NType type = emitAddress(expression, depth, &offset);
                if (type.isArray()) { materializeOffset(0, offset); return type.decayed(); }
                loadAtOffset(0, 0, type, offset);
                return type;
            }
            case ExprKind::Cast: return emitCast(expression, depth);
            case ExprKind::IncDec: return emitIncDec(expression, depth);
            case ExprKind::Sizeof: {
                NType type = inferExpressionType(expression->lhs.get());
                out_.movImm(0, type.objectBytes());
                return {BaseType::U32, 0};
            }
        }
        throw CompileError("internal error: invalid native expression");
    }

    NType inferExpressionType(Expr* expression) {
        switch (expression->kind) {
            case ExprKind::Constant:
            case ExprKind::StringLiteral:
            case ExprKind::Cast:
                return expression->type;
            case ExprKind::Sizeof:
                return {BaseType::U32, 0};
            case ExprKind::Variable:
            {
                VariableLocation location;
                if (tryLookupVariable(expression->text, location)) return location.type;
                if (Function* function = findFunction(expression->text)) return functionPointerType(*function);
                failAt(expression->where, "unknown variable or function '" + expression->text + "'");
            }
            case ExprKind::Unary: {
                NType type = inferExpressionType(expression->lhs.get());
                if (expression->text == "&") { ++type.pointers; return type; }
                if (expression->text == "*") {
                    if (!type.pointers) failAt(expression->where, "cannot dereference a non-pointer");
                    --type.pointers;
                    return type;
                }
                if (expression->text == "!") return {BaseType::I32, 0};
                if (!type.isFloat() && !type.isPointer() && type.scalarBytes() < 4u)
                    return {BaseType::I32, 0};
                return type;
            }
            case ExprKind::Index: {
                NType base = inferExpressionType(expression->lhs.get());
                if (base.isArray()) return base.elementType();
                if (!base.isPointer()) failAt(expression->where, "subscripted expression is not an array or pointer");
                return base.elementType();
            }
            case ExprKind::Member: {
                NType aggregate = inferExpressionType(expression->lhs.get());
                if (expression->postfix) {
                    if (!aggregate.isPointer()) failAt(expression->where, "'->' requires a pointer");
                    --aggregate.pointers;
                }
                const AggregateType* layout = findAggregate(aggregate.tag);
                if (!layout) failAt(expression->where, "member access requires a known aggregate type");
                for (const AggregateField& field : layout->fields)
                    if (field.name == expression->text) return field.type;
                failAt(expression->where, "unknown aggregate member '" + expression->text + "'");
            }
            case ExprKind::Assign:
            case ExprKind::IncDec:
                return inferExpressionType(expression->lhs.get());
            case ExprKind::Binary: {
                if (expression->text == "&&" || expression->text == "||" ||
                    isComparisonOperator(expression->text)) return {BaseType::I32, 0};
                NType lhs = inferExpressionType(expression->lhs.get());
                NType rhs = inferExpressionType(expression->rhs.get());
                if (lhs.isArray()) lhs = lhs.decayed();
                if (rhs.isArray()) rhs = rhs.decayed();
                if (expression->text=="<<" || expression->text==">>") return narmPromote(lhs);
                if (lhs.isPointer() && rhs.isPointer()) return {BaseType::I32, 0};
                if (lhs.isPointer() || rhs.isPointer()) return lhs.isPointer() ? lhs : rhs;
                return arithmeticType(lhs, rhs);
            }
            case ExprKind::Conditional: {
                NType whenTrue = inferExpressionType(expression->rhs.get());
                NType whenFalse = inferExpressionType(expression->third.get());
                return commonConditionalType(whenTrue, whenFalse);
            }
            case ExprKind::Call: {
                if (Function* function = findFunction(expression->text)) return function->returnType;
                if(expression->text=="sqrt"||expression->text=="narm_sqrt")return {BaseType::F64,0};
                if (expression->text == "narm_exit") return {BaseType::Void, 0};
                if (expression->text == "narm_umul32" || expression->text == "narm_smul32" ||
                    expression->text == "narm_mul_u64") return {BaseType::Void, 0};
                if (expression->text == "memcpy" || expression->text == "memmove" || expression->text == "memset")
                    return {BaseType::Void, 1};
                if (expression->text == "narm_bswap32" || expression->text == "narm_rbit32" ||
                    expression->text == "narm_clz32" || expression->text == "narm_ctz32") return {BaseType::U32, 0};
                if (expression->text == "narm_sin" || expression->text == "narm_cos" ||
                    expression->text == "narm_sqrtf" || expression->text == "sqrtf")
                    return {BaseType::F32, 0};
                if (isBuiltin(expression->text)) return {BaseType::I32, 0};
                NType callee = inferExpressionType(expression->lhs.get());
                if (!callee.function) failAt(expression->where, "called expression is not a function pointer");
                return callee.function->returnType;
            }
        }
        throw CompileError("internal error: cannot infer native expression type");
    }

    static NType commonConditionalType(NType lhs, NType rhs) {
        if (lhs.isArray()) lhs = lhs.decayed();
        if (rhs.isArray()) rhs = rhs.decayed();
        if (sameNType(lhs, rhs)) return lhs;
        if (lhs.isFloat() || rhs.isFloat()) return narmArithmeticType(lhs,rhs);
        if (lhs.isPointer()) return lhs;
        if (rhs.isPointer()) return rhs;
        return arithmeticType(lhs, rhs);
    }

    NType emitConditional(Expr* expression, unsigned depth) {
        NType resultType = commonConditionalType(inferExpressionType(expression->rhs.get()),
                                                 inferExpressionType(expression->third.get()));
        std::string otherwise = newLabel("conditional_false");
        std::string done = newLabel("conditional_done");
        emitConditionBranch(expression->lhs.get(), false, otherwise, depth + 1);
        NType trueType = emitExpression(expression->rhs.get(), depth + 1);
        convertValue(trueType, resultType, expression->rhs->where);
        out_.branch(done);
        out_.label(otherwise);
        NType falseType = emitExpression(expression->third.get(), depth + 1);
        convertValue(falseType, resultType, expression->third->where);
        out_.label(done);
        return resultType;
    }

    NType emitUnary(Expr* expression, unsigned depth) {
        if (expression->text == "&") {
            if (expression->lhs->kind == ExprKind::Variable) {
                VariableLocation ignored;
                if (!tryLookupVariable(expression->lhs->text, ignored)) {
                    if (Function* function = findFunction(expression->lhs->text))
                        return loadFunctionAddress(*function);
                }
            }
            NType result = emitAddress(expression->lhs.get(), depth + 1);
            ++result.pointers;
            return result;
        }
        NType type = emitExpression(expression->lhs.get(), depth + 1);
        if (expression->text == "*") {
            if (!type.isPointer()) failAt(expression->where, "cannot dereference a non-pointer");
            --type.pointers;
            if (type.isArray()) return type.decayed();
            loadAt(0, 0, type);
            return type;
        }
        if (expression->text == "+") return type;
        if(type.isWide())return emitWideUnary(expression,type);
        if (expression->text == "-") {
            if (type.isFloat()) {
                usesFpu_ = true;
                out_.vmovS0FromR0();
                out_.vnegF32();
                out_.vmovR0FromS0();
            } else out_.negate(0);
            return type;
        }
        if (expression->text == "~") { out_.bitNot(0); return type; }
        if (expression->text == "!") {
            compareWithZero(type);
            setBoolean(0);
            return {BaseType::I32, 0};
        }
        failAt(expression->where, "unsupported unary operator '" + expression->text + "'");
    }

    // No assignments, increments or calls: evaluating it cannot change a local.
    bool pureExpression(Expr* expression) const {
        if (!expression) return true;
        if (expression->kind == ExprKind::Assign || expression->kind == ExprKind::IncDec ||
            expression->kind == ExprKind::Call) return false;
        if (!pureExpression(expression->lhs.get()) || !pureExpression(expression->rhs.get()) ||
            !pureExpression(expression->third.get())) return false;
        for (const ExprPtr& argument : expression->args) if (!pureExpression(argument.get())) return false;
        return true;
    }

    // p->field or p[constant], p a local pointer scalar: the store can address
    // through the pointer with an immediate offset, after the value.
    bool localPointerTarget(Expr* lhs, VariableLocation& base, NType& type, uint32_t& offset) {
        if (optimizationLevel_ < 1) return false;
        Expr* pointer = nullptr;
        if (lhs->kind == ExprKind::Member && lhs->postfix) pointer = lhs->lhs.get();
        else if (lhs->kind == ExprKind::Index && lhs->rhs->kind == ExprKind::Constant &&
                 !lhs->rhs->type.isFloat() && !lhs->rhs->type.isPointer()) pointer = lhs->lhs.get();
        if (!pointer || pointer->kind != ExprKind::Variable) return false;
        if (!tryLookupVariable(pointer->text, base) || base.global) return false;
        if (!base.type.isPointer() || base.type.isArray()) return false;
        unsigned frameBase = 0;
        if (!registerHome(base) && !directScalar(base, frameBase)) return false;
        NType target = base.type;
        --target.pointers;
        if (lhs->kind == ExprKind::Index) {
            const uint64_t displacement = lhs->rhs->value * target.objectBytes();
            if (displacement > 4095u) return false;
            type = target; offset = static_cast<uint32_t>(displacement);
        } else {
            if (target.pointers || (target.base != BaseType::Struct && target.base != BaseType::Union)) return false;
            const AggregateType* aggregate = findAggregate(target.tag);
            if (!aggregate) return false;
            const AggregateField* field = nullptr;
            for (const AggregateField& candidate : aggregate->fields)
                if (candidate.name == lhs->text) { field = &candidate; break; }
            if (!field || field->offset > 4095u) return false;
            type = field->type; offset = field->offset;
        }
        return imm12Scalar(type, offset);
    }

    void loadVariableTo(unsigned dst, const VariableLocation& location) {
        if (const RegisterHome* home = registerHome(location)) {
            if (home->fp) out_.floatToCore(dst, home->reg);
            else out_.movReg(dst, home->reg);
            return;
        }
        unsigned base = 0;
        if (!directScalar(location, base)) throw CompileError("internal error: pointer local is not directly addressable");
        loadDirect(dst, base, location);
    }

    // Add a compile-time displacement to an address register (r0 or r2).
    void materializeOffset(unsigned reg, uint32_t offset) {
        if (!offset) return;
        if (offset <= 255u) { out_.addImm(reg, static_cast<uint8_t>(offset)); return; }
        unsigned temp = reg == 1u ? 3u : 1u;
        if (reg == 2u) temp = 3u;
        out_.movImm(temp, offset);
        out_.add(reg, reg, temp);
    }

    bool imm12Scalar(const NType& type, uint32_t offset) const {
        if (type.isArray() || type.isWide() || type.bitWidth) return false;
        if (!type.isPointer() && (type.base == BaseType::Struct || type.base == BaseType::Union)) return false;
        const uint32_t bytes = type.scalarBytes();
        return (bytes == 1u || bytes == 2u || bytes == 4u) && offset <= 4095u;
    }

    void loadAtOffset(unsigned dst, unsigned address, const NType& type, uint32_t offset) {
        if (!offset) { loadAt(dst, address, type); return; }
        if (!imm12Scalar(type, offset)) { materializeOffset(address, offset); loadAt(dst, address, type); return; }
        switch (type.scalarBytes()) {
            case 1: out_.memoryImm12(type.base == BaseType::I8 && !type.isPointer() ? ThumbEmitter::kLdrsbW
                                     : ThumbEmitter::kLdrbW, dst, address, offset); return;
            case 2: out_.memoryImm12(type.base == BaseType::I16 && !type.isPointer() ? ThumbEmitter::kLdrshW
                                     : ThumbEmitter::kLdrhW, dst, address, offset); return;
            default:
                if (dst < 8u && address < 8u && offset <= 124u && !(offset & 3u)) out_.load(dst, address, offset);
                else out_.memoryImm12(ThumbEmitter::kLdrW, dst, address, offset);
        }
    }

    void storeAtOffset(unsigned src, unsigned address, const NType& type, uint32_t offset) {
        if (!offset) { storeAt(src, address, type); return; }
        if (!imm12Scalar(type, offset)) { materializeOffset(address, offset); storeAt(src, address, type); return; }
        switch (type.scalarBytes()) {
            case 1: out_.memoryImm12(ThumbEmitter::kStrbW, src, address, offset); return;
            case 2: out_.memoryImm12(ThumbEmitter::kStrhW, src, address, offset); return;
            default:
                if (src < 8u && address < 8u && offset <= 124u && !(offset & 3u)) out_.store(src, address, offset);
                else out_.memoryImm12(ThumbEmitter::kStrW, src, address, offset);
        }
    }

    // With pending non-null, a constant member/index displacement is returned in
    // *pending instead of being added, so the access can encode it.
    NType emitAddress(Expr* expression, unsigned depth, uint32_t* pending = nullptr) {
        if (expression->kind == ExprKind::Variable) {
            VariableLocation location = lookupVariable(*expression);
            addressVariable(location);
            return location.type;
        }
        if (expression->kind == ExprKind::Unary && expression->text == "*") {
            NType pointer = emitExpression(expression->lhs.get(), depth + 1);
            if (!pointer.isPointer()) failAt(expression->where, "cannot dereference a non-pointer");
            --pointer.pointers;
            return pointer;
        }
        if (expression->kind == ExprKind::Index) {
            NType base = emitExpression(expression->lhs.get(), depth + 1);
            if (!base.isPointer()) failAt(expression->where, "subscripted expression is not an array or pointer");
            NType element = base.elementType();
            uint32_t scale = element.objectBytes();
            if (optimizationLevel_ >= 1 && expression->rhs->kind == ExprKind::Constant &&
                !expression->rhs->type.isFloat() && !expression->rhs->type.isPointer()) {
                uint32_t offset = expression->rhs->value * scale;
                if (pending && offset <= 4095u && *pending + offset <= 4095u) { *pending += offset; return element; }
                if (offset && offset <= 255u) out_.addImm(0, static_cast<uint8_t>(offset));
                else if (offset) {
                    out_.movImm(1, offset);
                    out_.add(0, 0, 1);
                }
                return element;
            }
            if (optimizationLevel_ >= 1 && registerSpillDepth_ == 0u) {
                out_.movReg(5, 0);
                ++registerSpillDepth_;
                NType index = emitExpression(expression->rhs.get(), depth + 2u);
                --registerSpillDepth_;
                if (index.isPointer() || index.isFloat()) failAt(expression->where, "array index must be an integer");
                if (scale && !(scale & (scale - 1u))) {
                    unsigned shift = 0;
                    for (uint32_t size = scale; size > 1u; size >>= 1) ++shift;
                    out_.addShifted(0, 5, 0, shift);
                } else {
                    out_.movImm(1, scale);
                    out_.mul(0, 1);
                    out_.add(0, 5, 0);
                }
                return element;
            }
            storeFrame(0, spillOffset(depth));
            NType index = emitExpression(expression->rhs.get(), depth + 2);
            if (index.isPointer() || index.isFloat()) failAt(expression->where, "array index must be an integer");
            if (scale != 1u) {
                if (optimizationLevel_ >= 1 && scale && !(scale & (scale - 1u))) {
                    unsigned shift = 0;
                    for (uint32_t size = scale; size > 1u; size >>= 1) ++shift;
                    out_.lslImm(0, 0, static_cast<uint8_t>(shift));
                } else {
                    out_.movImm(1, scale);
                    out_.mul(0, 1);
                }
            }
            out_.movReg(1, 0);
            loadFrame(0, spillOffset(depth));
            out_.add(0, 0, 1);
            return element;
        }
        if (expression->kind == ExprKind::Member) {
            NType aggregateType;
            if (expression->postfix) {
                aggregateType = emitExpression(expression->lhs.get(), depth + 1);
                if (!aggregateType.isPointer()) failAt(expression->where, "'->' requires a pointer");
                --aggregateType.pointers;
            } else {
                aggregateType = emitAddress(expression->lhs.get(), depth + 1, pending);
            }
            if (aggregateType.pointers ||
                (aggregateType.base != BaseType::Struct && aggregateType.base != BaseType::Union))
                failAt(expression->where, "member access requires a struct or union object");
            const AggregateType* aggregate = findAggregate(aggregateType.tag);
            if (!aggregate) failAt(expression->where, "unknown aggregate layout '" + aggregateType.tag + "'");
            const AggregateField* field = nullptr;
            for (const AggregateField& candidate : aggregate->fields)
                if (candidate.name == expression->text) { field = &candidate; break; }
            if (!field) failAt(expression->where, "aggregate '" + aggregateType.tag +
                               "' has no member named '" + expression->text + "'");
            if (field->offset) {
                if (pending && *pending + field->offset <= 4095u) *pending += field->offset;
                else {
                    if (pending && *pending) { materializeOffset(0, *pending); *pending = 0; }
                    out_.movImm(1, field->offset);
                    out_.add(0, 0, 1);
                }
            }
            return field->type;
        }
        failAt(expression->where, "expression is not an assignable object");
    }

    NType emitConvertedExpression(Expr* expression,const NType& target,unsigned depth) {
        if(target.isFloat32())usesFpu_=true;
        uint64_t bits;NarmConstant constant;
        if(narmEvaluateConstant(expression,constant) && narmConvertConstant(constant.bits,constant.type,target,bits)) {
            out_.movImm(0,(uint32_t)bits);if(target.isWide())out_.movImm(1,(uint32_t)(bits>>32));
        } else {
            NType source=emitExpression(expression,depth);convertValue(source,target,expression->where);
        }
        return target;
    }
    NType emitCast(Expr* expression,unsigned depth) {
        return emitConvertedExpression(expression->lhs.get(),expression->type,depth+1);
    }

    void convertValue(const NType& source, const NType& target, const Token& where) {
        if(source.isWide() || target.isWide()) {
            emitWideConversion(source,target,where);return;
        }
        if (source.isFloat() && !target.isFloat()) {
            usesFpu_ = true;
            if (target.isPointer()) failAt(where, "cannot convert float to a pointer");
            out_.vmovS0FromR0();
            if (target.isUnsigned()) out_.vcvtS0U32FromF32();
            else out_.vcvtS0S32FromF32();
            out_.vmovR0FromS0();
        } else if (!source.isFloat() && target.isFloat()) {
            usesFpu_ = true;
            if (source.isPointer()) failAt(where, "cannot convert a pointer to float");
            out_.vmovS0FromR0();
            if (source.isUnsigned()) out_.vcvtS0F32FromU32();
            else out_.vcvtS0F32FromS32();
            out_.vmovR0FromS0();
        }
        if (!target.isPointer() && !target.isArray()) {
            if (target.scalarBytes() == 1u) {
                out_.movImm(1, 0xffu);
                out_.bitAnd(0, 1);
                if (target.base == BaseType::I8) out_.signExtendByte(0, 0);
            } else if (target.scalarBytes() == 2u) {
                out_.movImm(1, 0xffffu);
                out_.bitAnd(0, 1);
                if (target.base == BaseType::I16) out_.signExtendHalf(0, 0);
            }
        }
    }

    NType emitIncDec(Expr* expression, unsigned depth) {
        rejectReadOnlyStore(expression->lhs.get());
        VariableLocation mapped;
        if(mappedVariable(expression->lhs.get(),mapped))return emitRegisterIncDec(expression,depth,mapped);
        if(inferExpressionType(expression->lhs.get()).isFloat32()) {
            NType type=emitAddress(expression->lhs.get(),depth+1);storeFrame(0,spillOffset(depth));
            loadAt(0,0,type);if(expression->postfix)storeFrame(0,spillOffset(depth+1));
            out_.movImm(1,1);emitBinaryOperation(expression->text=="++"?"+":"-",type,{BaseType::I32,0},expression->where);
            out_.movReg(1,0);loadFrame(2,spillOffset(depth));storeAt(1,2,type);
            if(expression->postfix)loadFrame(0,spillOffset(depth+1));else out_.movReg(0,1);return type;
        }
        if(inferExpressionType(expression->lhs.get()).isWide())return emitWideIncDec(expression,depth);
        NType type = emitAddress(expression->lhs.get(), depth + 1);
        if (type.isArray() || type.isFloat())
            failAt(expression->where, "increment/decrement requires an integer or pointer scalar");
        storeFrame(0, spillOffset(depth));
        loadAt(0, 0, type);
        storeFrame(0, spillOffset(depth + 1));
        uint32_t amount = type.isPointer() ? type.elementType().objectBytes() : 1u;
        out_.movImm(1, amount);
        if (expression->text == "++") out_.add(0, 0, 1);
        else out_.sub(0, 0, 1);
        out_.movReg(1, 0);
        loadFrame(0, spillOffset(depth));
        storeAt(1, 0, type);
        if (expression->postfix) loadFrame(0, spillOffset(depth + 1));
        else out_.movReg(0, 1);
        return type;
    }

    NType emitAssignment(Expr* expression, unsigned depth) {
        rejectReadOnlyStore(expression->lhs.get());
        VariableLocation mapped;
        if(mappedVariable(expression->lhs.get(),mapped))return emitRegisterAssignment(expression,depth,mapped);
        if(inferExpressionType(expression->lhs.get()).isWide() ||
           inferExpressionType(expression->rhs.get()).isWide())return emitWideAssignment(expression,depth);
        {
            // A named frame/arena scalar needs no materialized address.
            VariableLocation location;
            unsigned base = 0;
            if (expression->lhs->kind == ExprKind::Variable &&
                tryLookupVariable(expression->lhs->text, location) && directScalar(location, base)) {
                const NType lhsType = location.type;
                if (expression->text == "=" || expression->text.empty()) {
                    NType rhsType = emitExpression(expression->rhs.get(), depth + 2);
                    convertValue(rhsType, lhsType, expression->where);
                } else {
                    loadDirect(0, base, location);
                    storeFrame(0, spillOffset(depth + 1));
                    NType rhsType = emitExpression(expression->rhs.get(), depth + 3);
                    out_.movReg(1, 0);
                    loadFrame(0, spillOffset(depth + 1));
                    std::string op = expression->text.substr(0, expression->text.size() - 1u);
                    NType resultType = emitBinaryOperation(op, lhsType, rhsType, expression->where);
                    convertValue(resultType, lhsType, expression->where);
                }
                storeDirect(0, base, location);
                return lhsType;
            }
        }
        {
            VariableLocation base;
            NType fieldType;
            uint32_t fieldOffset = 0;
            if ((expression->text == "=" || expression->text.empty()) &&
                localPointerTarget(expression->lhs.get(), base, fieldType, fieldOffset) &&
                pureExpression(expression->rhs.get())) {
                NType rhsType = emitExpression(expression->rhs.get(), depth + 2);
                convertValue(rhsType, fieldType, expression->where);
                loadVariableTo(2, base);
                storeAtOffset(0, 2, fieldType, fieldOffset);
                return fieldType;
            }
        }
        uint32_t lhsOffset = 0;
        NType lhsType = emitAddress(expression->lhs.get(), depth + 1, &lhsOffset);
        if (lhsType.isArray()) failAt(expression->where, "array objects are not assignable");
        storeFrame(0, spillOffset(depth));

        if (expression->text == "=" || expression->text.empty()) {
            NType rhsType = emitExpression(expression->rhs.get(), depth + 2);
            convertValue(rhsType, lhsType, expression->where);
        } else {
            loadAtOffset(0, 0, lhsType, lhsOffset);
            storeFrame(0, spillOffset(depth + 1));
            NType rhsType = emitExpression(expression->rhs.get(), depth + 3);
            out_.movReg(1, 0);
            loadFrame(0, spillOffset(depth + 1));
            std::string op = expression->text.substr(0, expression->text.size() - 1u);
            NType resultType = emitBinaryOperation(op, lhsType, rhsType, expression->where);
            convertValue(resultType, lhsType, expression->where);
        }

        out_.movReg(1, 0);
        loadFrame(2, spillOffset(depth));
        storeAtOffset(1, 2, lhsType, lhsOffset);
        out_.movReg(0, 1);
        return lhsType;
    }

    NType emitBinary(Expr* expression, unsigned depth) {
        const std::string& op = expression->text;
        if (op == "&&" || op == "||") return emitLogical(expression, depth);
        if(inferExpressionType(expression->lhs.get()).isWide() ||
           inferExpressionType(expression->rhs.get()).isWide())return emitWideBinary(expression,depth);
        if (isComparisonOperator(op) && emitFloatComparison(expression, depth)) {
            setBoolean(floatComparisonCondition(op));
            return {BaseType::I32, 0};
        }

        // A low contiguous mask after a shift is an unsigned bit extraction.
        // Arithmetic right shift is also safe when no sign-fill bit survives.
        if (optimizationLevel_ >= 1 && op == "&" && expression->rhs->kind == ExprKind::Constant &&
            !expression->rhs->type.isFloat() && expression->lhs->kind == ExprKind::Binary &&
            expression->lhs->text == ">>" && expression->lhs->rhs->kind == ExprKind::Constant &&
            !expression->lhs->rhs->type.isFloat()) {
            uint32_t mask = expression->rhs->value;
            uint32_t shift = expression->lhs->rhs->value;
            if (mask && mask != 0xffffffffu && !(mask & (mask + 1u)) && shift < 32u) {
                unsigned width = 0;
                for (uint32_t bits = mask; bits; bits >>= 1) ++width;
                NType input = inferExpressionType(expression->lhs->lhs.get());
                if (!input.isFloat() && !input.isPointer() && shift + width <= 32u) {
                    emitExpression(expression->lhs->lhs.get(), depth + 2u);
                    out_.bitfieldExtract(0, 0, static_cast<uint8_t>(shift), static_cast<uint8_t>(width), false);
                    return arithmeticType(inferExpressionType(expression->lhs.get()), expression->rhs->type);
                }
            }
        }

        // GCC performs these during combine/strength-reduction.  Handle them
        // before the generic two-operand path so constants do not consume r5
        // or a spill slot and expensive divide/multiply instructions disappear.
        if (optimizationLevel_ >= 1 && expression->rhs &&
            expression->rhs->kind == ExprKind::Constant &&
            !expression->rhs->type.isFloat()) {
            const uint32_t immediate = expression->rhs->value;
            NType lhsType = emitExpression(expression->lhs.get(), depth + 1);
            NType rhsType = expression->rhs->type;
            if (!lhsType.isPointer() && !lhsType.isFloat()) {
                if (op == "+" && immediate <= 255u) {
                    out_.addImm(0, (uint8_t)immediate);
                    return arithmeticType(lhsType, rhsType);
                }
                if (op == "-" && immediate <= 255u) {
                    out_.subImm(0, (uint8_t)immediate);
                    return arithmeticType(lhsType, rhsType);
                }
                if ((op == "<<" || op == ">>") && immediate > 0u && immediate < 32u) {
                    if (op == "<<") out_.lslImm(0, 0, (uint8_t)immediate);
                    else if (lhsType.isUnsigned()) out_.lsrImm(0, 0, (uint8_t)immediate);
                    else out_.asrImm(0, 0, (uint8_t)immediate);
                    return lhsType;
                }
                if (op == "*" && immediate == 0u) {
                    out_.movImm(0, 0);
                    return arithmeticType(lhsType, rhsType);
                }
                if (op == "*" && (immediate & (immediate - 1u)) == 0u) {
                    uint8_t shift = 0;
                    while ((1u << shift) != immediate) ++shift;
                    out_.lslImm(0, 0, shift);
                    return arithmeticType(lhsType, rhsType);
                }
                if (op == "/" && lhsType.isUnsigned() && immediate != 0u &&
                    (immediate & (immediate - 1u)) == 0u) {
                    uint8_t shift = 0;
                    while ((1u << shift) != immediate) ++shift;
                    if (shift) out_.lsrImm(0, 0, shift);
                    return arithmeticType(lhsType, rhsType);
                }
                if (op == "%" && lhsType.isUnsigned() && immediate != 0u &&
                    (immediate & (immediate - 1u)) == 0u) {
                    out_.movImm(1, immediate - 1u);
                    out_.bitAnd(0, 1);
                    return arithmeticType(lhsType, rhsType);
                }
                if (isComparisonOperator(op) && immediate <= 255u) {
                    out_.cmpImm(0, (uint8_t)immediate);
                    setBoolean(comparisonCondition(op, lhsType.isUnsigned() || rhsType.isUnsigned()));
                    return {BaseType::I32, 0};
                }
            }
            // The specialized path emitted lhs already. Complete the generic
            // operation with an immediate materialized in r1.
            out_.movImm(1, immediate);
            return emitBinaryOperation(op, lhsType, rhsType, expression->where);
        }

        NType lhsType = emitExpression(expression->lhs.get(), depth + 1);
        NType rhsType;
        if (registerSpillDepth_ == 0u) {
            // r5 is callee-saved and otherwise unused by generated code. Keep
            // the outer expression's left operand there instead of bouncing
            // it through the PSRAM-backed native stack.
            out_.movReg(5, 0);
            ++registerSpillDepth_;
            rhsType = emitExpression(expression->rhs.get(), depth + 2);
            --registerSpillDepth_;
            out_.movReg(1, 0);
            out_.movReg(0, 5);
        } else {
            storeFrame(0, spillOffset(depth));
            rhsType = emitExpression(expression->rhs.get(), depth + 2);
            out_.movReg(1, 0);
            loadFrame(0, spillOffset(depth));
        }

        return emitBinaryOperation(op, lhsType, rhsType, expression->where);
    }

    NType emitBinaryOperation(const std::string& op, const NType& lhsType, const NType& rhsType,
                              const Token& where) {
        if (lhsType.isFloat() || rhsType.isFloat()) {
            usesFpu_ = true;
            if (lhsType.isPointer() || rhsType.isPointer())
                failAt(where, "cannot mix floating-point and pointer operands");
            out_.vmovS0FromR0();
            if (!lhsType.isFloat()) {
                if (lhsType.isUnsigned()) out_.vcvtS0F32FromU32();
                else out_.vcvtS0F32FromS32();
            }
            out_.vmovS1FromR1();
            if (!rhsType.isFloat()) {
                if (rhsType.isUnsigned()) out_.vcvtS1F32FromU32();
                else out_.vcvtS1F32FromS32();
            }
            if (op == "+") out_.vaddF32();
            else if (op == "-") out_.vsubF32();
            else if (op == "*") out_.vmulF32();
            else if (op == "/") out_.vdivF32();
            else if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") {
                out_.vcmpF32();
                out_.vmrsFlags();
                setBoolean(floatComparisonCondition(op));
                return {BaseType::I32, 0};
            } else failAt(where, "operator '" + op + "' is not valid for float operands");
            out_.vmovR0FromS0();
            return {BaseType::F32, 0};
        }

        if ((op == "+" || op == "-") && lhsType.isPointer() && !rhsType.isPointer()) {
            out_.movImm(2, lhsType.elementType().objectBytes());
            out_.mul(1, 2);
        }
        if (op == "+" && rhsType.isPointer() && !lhsType.isPointer()) {
            out_.movImm(2, rhsType.elementType().objectBytes());
            out_.mul(0, 2);
        }

        if (op == "+") {
            out_.add(0, 0, 1);
            return lhsType.isPointer() ? lhsType : rhsType;
        }
        if (op == "-") {
            out_.sub(0, 0, 1);
            if (lhsType.isPointer() && rhsType.isPointer()) {
                out_.movImm(1, lhsType.elementType().objectBytes());
                out_.divide(0, 0, 1, false);
                return {BaseType::I32, 0};
            }
            return lhsType;
        }
        if (op == "*") { out_.mul(0, 1); return arithmeticType(lhsType, rhsType); }
        if (op == "/") {
            out_.divide(0, 0, 1, lhsType.isUnsigned() || rhsType.isUnsigned());
            return arithmeticType(lhsType, rhsType);
        }
        if (op == "%") {
            out_.movReg(2, 0);
            out_.divide(0, 0, 1, lhsType.isUnsigned() || rhsType.isUnsigned());
            // GCC uses MLS for remainder on Armv8-M: lhs - (lhs / rhs) * rhs.
            out_.multiplySubtract(0, 1, 0, 2);
            return arithmeticType(lhsType, rhsType);
        }
        if (op == "&") { out_.bitAnd(0, 1); return arithmeticType(lhsType, rhsType); }
        if (op == "|") { out_.bitOr(0, 1); return arithmeticType(lhsType, rhsType); }
        if (op == "^") { out_.bitXor(0, 1); return arithmeticType(lhsType, rhsType); }
        if (op == "<<") { out_.lsl(0, 1); return lhsType; }
        if (op == ">>") {
            if (lhsType.isUnsigned()) out_.lsr(0, 1); else out_.asr(0, 1);
            return lhsType;
        }
        if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") {
            out_.cmpReg(0, 1);
            unsigned condition = comparisonCondition(op, lhsType.isUnsigned() || rhsType.isUnsigned());
            setBoolean(condition);
            return {BaseType::I32, 0};
        }
        failAt(where, "unsupported binary operator '" + op + "'");
    }

    NType emitLogical(Expr* expression, unsigned depth) {
        bool isOr = expression->text == "||";
        std::string trueLabel = newLabel("logical_true");
        std::string falseLabel = newLabel("logical_false");
        std::string done = newLabel("logical_done");
        NType lhsType = emitExpression(expression->lhs.get(), depth + 1);
        compareWithZero(lhsType);
        out_.branchIf(isOr ? 1u : 0u, isOr ? trueLabel : falseLabel);
        NType rhsType = emitExpression(expression->rhs.get(), depth + 1);
        compareWithZero(rhsType);
        out_.branchIf(1, trueLabel);
        out_.label(falseLabel);
        out_.movImm(0, 0);
        out_.branch(done);
        out_.label(trueLabel);
        out_.movImm(0, 1);
        out_.label(done);
        return {BaseType::I32, 0};
    }

#include "narmcc_wide.inc"
#include "narmcc_ir.inc"
#include "narmcc_ir_opt.inc"
#include "narmcc_ir_ra.inc"
#include "narmcc_ir_emit.inc"

    static NType arithmeticType(const NType& lhs, const NType& rhs) {
        return narmArithmeticType(lhs,rhs);
    }

    static unsigned comparisonCondition(const std::string& op, bool isUnsigned) {
        if (op == "==") return 0;
        if (op == "!=") return 1;
        if (op == "<") return isUnsigned ? 3u : 11u;
        if (op == ">") return isUnsigned ? 8u : 12u;
        if (op == "<=") return isUnsigned ? 9u : 13u;
        return isUnsigned ? 2u : 10u;
    }

    static unsigned floatComparisonCondition(const std::string& op) {
        if (op == "==") return 0;
        if (op == "!=") return 1;
        if (op == "<") return 4;
        if (op == "<=") return 9;
        if (op == ">") return 12;
        return 10;
    }

    void setBoolean(unsigned condition) {
        std::string yes = newLabel("bool_true");
        std::string done = newLabel("bool_done");
        out_.branchIf(condition, yes);
        out_.movImm(0, 0);
        out_.branch(done);
        out_.label(yes);
        out_.movImm(0, 1);
        out_.label(done);
    }

    NType emitCall(Expr* expression, unsigned depth) {
        Function* callee = findFunction(expression->text);
        bool standardName = expression->text == "sqrtf" || expression->text == "sqrt" || expression->text == "memcpy" ||
                            expression->text == "memmove" || expression->text == "memset";
        if (isBuiltin(expression->text) && !(standardName && callee && callee->defined))
            return emitBuiltin(expression, depth);
        std::shared_ptr<FunctionSignature> indirectSignature;
        uint32_t targetSlot = 0;
        if (callee) {
            if (!callee->defined)
                failAt(expression->where, "function '" + expression->text + "' is declared but not defined");
        } else {
            NType targetType = inferExpressionType(expression->lhs.get());
            if (!targetType.function)
                failAt(expression->where, "called expression is not a function pointer");
            indirectSignature = targetType.function;
            targetSlot = spillOffset(depth);
            NType emittedTarget = emitExpression(expression->lhs.get(), depth + 1u);
            if (!emittedTarget.function)
                failAt(expression->where, "called expression did not produce a function pointer");
            storeFrame(0, targetSlot);
        }
        size_t parameterCount = callee ? callee->params.size() : indirectSignature->params.size();
        bool variadic = callee ? callee->variadic : indirectSignature->variadic;
        if ((!variadic && expression->args.size() != parameterCount) ||
            (variadic && expression->args.size() < parameterCount))
            failAt(expression->where, "wrong argument count in function call");
        unsigned argumentDepth = depth + (callee ? 0u : 1u);
        uint32_t base=spillOffset(argumentDepth);
        unsigned argumentWords=0;
        for(size_t i=0;i<expression->args.size();++i) {
            NType expected=i<parameterCount?(callee?callee->params[i].type:indirectSignature->params[i]):
                narmPromote(inferExpressionType(expression->args[i].get()));
            if(i>=parameterCount && expected.isFloat32())expected={BaseType::F64,0};
            if(expected.isWide())argumentWords=(argumentWords+1u)&~1u;
            emitConvertedExpression(expression->args[i].get(),expected,argumentDepth+8u+(unsigned)i);
            if(expected.isWide())storePairFrame(base+argumentWords*4u);
            else storeFrame(0,base+argumentWords*4u);
            argumentWords+=expected.isWide()?2u:1u;
        }
        uint32_t stackedBytes=argumentWords>4u?alignUp((argumentWords-4u)*4u,8u):0u;
        if(stackedBytes) {
            out_.adjustSp(stackedBytes,true);
            for(unsigned word=4;word<argumentWords;++word) {
                loadFrame(0,base+word*4u);out_.movReg(2,13);
                uint32_t offset=(word-4u)*4u;
                if(offset<=124u)out_.store(0,2,offset);
                else{out_.movImm(3,offset);out_.add(2,2,3);out_.store(0,2);}
            }
        }
        // loadFrame uses r2/r3 as address scratch beyond offset 124. Loading
        // r3 last through that helper would destroy the already-loaded r2
        // argument. Resolve the argument block once before loading r0-r3.
        // r5 can hold an enclosing binary expression's left operand. Keep
        // the indirect target in caller-saved r12 until the arguments are
        // loaded; argument addressing below needs r4 and may scratch r2/r3.
        const bool crossSection = callee && codeSection(*callee) != emittingSection_;
        if (crossSection || !callee) {
            if (crossSection) loadFunctionPointer(4, *callee);
            else loadFrame(4, targetSlot);
            out_.movReg(12, 4);
        }
        if (!expression->args.empty()) {
            addressFrame(4, base);
            for (size_t i = 0; i < std::min<size_t>(4u, argumentWords); ++i)
                out_.load(static_cast<unsigned>(i), 4, static_cast<uint32_t>(i) * 4u);
        }
        if (callee && !crossSection) out_.call(functionLabel(callee->name));
        else {
            out_.movReg(4, 12);
            out_.blx(4);
        }
        if (stackedBytes) out_.adjustSp(stackedBytes, false);
        return callee ? callee->returnType : indirectSignature->returnType;
    }

    struct GpuBuiltin {
        const char* name;
        uint32_t command;
        unsigned argc;
        unsigned pointerMask;
        unsigned directWords;
    };

    static const GpuBuiltin* gpuBuiltin(const std::string& name) {
        static constexpr GpuBuiltin builtins[] = {
            {"narm_gpu_get_caps",         0x0001, 1, 1, 0},
            {"narm_gpu_get_status",       0x0002, 1, 1, 0},
            {"narm_gpu_write_heap",       0x0003, 3, 2, 0},
            {"narm_gpu_submit_pass",      0x0004, 1, 0, 0},
            {"narm_gpu_copy_rect",        0x0005, 1, 1, 14},
            {"narm_gpu_fence",            0x0006, 1, 0, 0},
            {"narm_gpu_present",          0x0007, 2, 0, 0},
            {"narm_gpu_read_memory",      0x0008, 3, 4, 0},
            {"narm_gpu_back_target",      0x0100, 0, 0, 0},
            {"narm_gpu_encode_pass",      0x0101, 6, 1, 0},
            {"narm_gpu_encode_tile",      0x0102, 3, 1, 0},
            {"narm_gpu_link_status",      0x0104, 1, 1, 0},
            {"narm_gpu_abort",            0x0105, 0, 0, 0},
            {"narm_gpu_reset",            0x0106, 0, 0, 0},
            {"narm_gpu_frame_ready",      0x0107, 0, 0, 0},
            {"narm_gpu_try_present",      0x0108, 2, 0, 0},
            {"narm_gpu_write_heap_during_pass", 0x010B, 3, 2, 0},
        };
        for (const auto& builtin : builtins)
            if (name == builtin.name) return &builtin;
        return nullptr;
    }

    static bool isBuiltin(const std::string& name) {
        static const std::unordered_set<std::string> names = {
            "sqrt", "narm_sqrt",
            "narm_umul32", "narm_smul32", "narm_mul_u64", "narm_bswap32", "narm_rbit32",
            "narm_clz32", "narm_ctz32", "narm_sqrtf", "sqrtf", "memcpy", "memmove", "memset",
            "narm_yield", "narm_millis", "narm_micros", "narm_random_u32", "narm_sleep_ms", "narm_exit",
            "narm_get_pid", "narm_has_focus", "narm_get_run_mode",
            "narm_get_effective_run_mode", "narm_poll_system_event",
            "narm_run_program", "narm_spawn_program", "narm_spawn_background",
            "narm_get_program_path", "narm_code_write", "narm_sin", "narm_cos",
            "narm_usb_storage_enable", "narm_usb_storage_disable",
            "narm_usb_storage_status",
            "narm_audio_status", "narm_audio_ready", "narm_audio_voices",
            "narm_audio_underruns",
            "narm_storage_mount", "narm_file_exists", "narm_file_create",
            "narm_file_delete", "narm_file_rename", "narm_file_size",
            "narm_file_read", "narm_file_write", "narm_dir_make",
            "narm_dir_delete", "narm_dir_entry",
            "narm_file_open", "narm_file_read_open", "narm_file_write_open",
            "narm_file_sync", "narm_file_close",
            "narm_gpu_submit",
            "narm_key_down", "narm_ps2_key_down", "narm_next_key_event", "vmByteAddress",
            "narm_mouse_get_state", "narm_mouse_poll_event", "narm_mouse_read_motion",
            "narm_mouse_set_cursor_visible", "narm_mouse_set_relative_mode", "narm_mouse_dropped_events"
        };
        return names.count(name) != 0 || gpuBuiltin(name) != nullptr;
    }

    void requireArity(Expr* expression, size_t expected) {
        if (expression->args.size() != expected)
            failAt(expression->where, expression->text + " expects " + std::to_string(expected) + " argument(s)");
    }

    // Shared base-ABI helpers avoid expanding a large loop at every call.
    // Aligned spans use words, incompatible alignments use bytes. Scheduling
    // polls occur at most every 256 copied bytes and preserve progress.
    // Shared slow path of optimized safepoints.  Callers save r0/lr (keeping
    // 8-byte alignment); every other caller-saved register survives too.
    void emitYieldHelper(bool fp) {
        out_.label(fp ? ".builtin.yield_fp" : ".builtin.yield");
        out_.emit16(0xE92Du); out_.emit16(0x500Fu);                 // push {r0-r3, r12, lr}
        if (fp) { out_.emit16(0xED2Du); out_.emit16(0x0A10u); }     // vpush {s0-s15}
        out_.emit16(0x4650u);                                       // mov r0, sl
        out_.emit16(0x2100u);                                       // movs r1, #0
        out_.emit16(0xF8DAu); out_.emit16(0x2008u);                 // ldr.w r2, [sl, #8]
        out_.emit16(0x6952u);                                       // ldr r2, [r2, #20]
        out_.emit16(0x4790u);                                       // blx r2  (NativeApi.yield)
        if (fp) { out_.emit16(0xECBDu); out_.emit16(0x0A10u); }     // vpop {s0-s15}
        out_.emit16(0xE8BDu); out_.emit16(0x900Fu);                 // pop {r0-r3, r12, pc}
    }

    void emitMemoryHelper(const std::string& name) {
        bool fill = name == "memset";
        std::string done = newLabel("memory_done");
        std::string backward = newLabel("memory_backward");
        if (const char* map = std::getenv("NARMCC_MAP"))
            if (FILE* f = std::fopen(map, "a")) { std::fprintf(f, "%s %08x builtin_%s\n", codeSectionName(emittingSection_), unsigned(out_.offset()), name.c_str()); std::fclose(f); }
        out_.label(".builtin." + name);
        out_.pushR4R5R7Lr();
        out_.adjustSp(16, true);
        out_.movReg(7, 13);
        out_.store(0, 7, 12);
        out_.cmpImm(2, 0);
        out_.branchIf(0, done);
        if (fill) {
            out_.movImm(3, 255);
            out_.bitAnd(1, 3);
            out_.addShifted(1, 1, 1, 8);
            out_.addShifted(1, 1, 1, 16);
        }
        if (name == "memmove") {
            std::string forward = newLabel("memory_forward");
            out_.cmpReg(0, 1);
            out_.branchIf(9, forward); // dst <= src
            out_.sub(3, 0, 1);
            out_.cmpReg(3, 2);
            out_.branchIf(3, backward); // dst - src < size
            out_.label(forward);
        }
        auto poll = [&]() {
            out_.store(0, 7, 0); out_.store(1, 7, 4); out_.store(2, 7, 8);
            emitSafepoint();
            out_.load(0, 7, 0); out_.load(1, 7, 4); out_.load(2, 7, 8);
            out_.movImm(3, 0);
        };
        auto direction = [&](bool reverse) {
            std::string prefix = newLabel("memory_align");
            std::string words = newLabel("memory_words");
            std::string bytes = newLabel("memory_bytes");
            std::string mismatched = newLabel("memory_unaligned");
            out_.movImm(3, 0);
            if (!fill) {
                out_.movReg(4, 0);
                out_.bitXor(4, 1);
                out_.movImm(3, 3);
                out_.bitAnd(4, 3);
                out_.cmpImm(4, 0);
                out_.branchIf(1, mismatched);
            }
            out_.label(prefix);
            out_.movReg(4, 0);
            out_.movImm(3, 3);
            out_.bitAnd(4, 3);
            out_.cmpImm(4, 0);
            std::string aligned = newLabel("memory_aligned");
            out_.branchIf(0, aligned);
            auto transfer = [&](unsigned width) {
                if (reverse) {
                    out_.subImm(0, static_cast<uint8_t>(width));
                    if (!fill) out_.subImm(1, static_cast<uint8_t>(width));
                }
                if (fill) {
                    if (width == 4u) out_.store(1, 0);
                    else out_.storeByte(1, 0);
                } else {
                    if (width == 4u) { out_.load(4, 1); out_.store(4, 0); }
                    else { out_.loadByte(4, 1); out_.storeByte(4, 0); }
                }
                if (!reverse) {
                    out_.addImm(0, static_cast<uint8_t>(width));
                    if (!fill) out_.addImm(1, static_cast<uint8_t>(width));
                }
                out_.subImm(2, static_cast<uint8_t>(width));
            };
            transfer(1);
            out_.cmpImm(2, 0);
            out_.branchIf(0, done);
            out_.branch(prefix);
            out_.label(aligned);
            out_.movImm(3, 0);
            if (!reverse) {
                // 16 bytes per iteration; the poll counter still counts words.
                std::string block = newLabel("memory_block");
                out_.label(block);
                out_.cmpImm(2, 16);
                out_.branchIf(3, words);
                if (fill) {
                    out_.store(1, 0, 0); out_.store(1, 0, 4); out_.store(1, 0, 8); out_.store(1, 0, 12);
                } else {
                    out_.load(4, 1, 0); out_.load(5, 1, 4); out_.store(4, 0, 0); out_.store(5, 0, 4);
                    out_.load(4, 1, 8); out_.load(5, 1, 12); out_.store(4, 0, 8); out_.store(5, 0, 12);
                    out_.addImm(1, 16);
                }
                out_.addImm(0, 16);
                out_.subImm(2, 16);
                out_.addImm(3, 4);
                out_.cmpImm(3, 64);
                out_.branchIf(1, block);
                poll();
                out_.branch(block);
            }
            out_.label(words);
            out_.cmpImm(2, 4);
            out_.branchIf(3, bytes);
            transfer(4);
            out_.addImm(3, 1);
            out_.cmpImm(3, 64);
            out_.branchIf(1, words);
            poll();
            out_.branch(words);
            out_.label(mismatched);
            out_.movImm(3, 0);
            out_.label(bytes);
            out_.cmpImm(2, 0);
            out_.branchIf(0, done);
            transfer(1);
            out_.addImm(3, 1);
            out_.cmpImm(3, 255);
            out_.branchIf(1, bytes);
            poll();
            out_.branch(bytes);
        };
        direction(false);
        if (name == "memmove") {
            out_.label(backward);
            out_.add(0, 0, 2);
            out_.add(1, 1, 2);
            direction(true);
        }
        out_.label(done);
        out_.load(0, 7, 12);
        out_.movReg(13, 7);
        out_.adjustSp(16, false);
        out_.popR4R5R7Pc();
    }

    NType emitBuiltin(Expr* expression, unsigned depth) {
        const std::string& name = expression->text;
        if(name=="sqrt"||name=="narm_sqrt") {
            requireArity(expression,1);emitConvertedExpression(expression->args[0].get(),{BaseType::F64,0},depth+8u);
            out_.movImm(2,0);out_.movImm(3,0);emitNumericService(NARM_NUM_F64_SQRT);return {BaseType::F64,0};
        }
        if (name == "narm_sqrtf" || name == "sqrtf") {
            requireArity(expression, 1);
            emitConvertedExpression(expression->args[0].get(),{BaseType::F32,0},depth+8u);
            usesFpu_ = true;
            out_.floatFromCore(0, 0);
            out_.floatUnary(0, true);
            out_.floatToCore(0, 0);
            return {BaseType::F32, 0};
        }
        if (name == "narm_bswap32" || name == "narm_rbit32" || name == "narm_clz32" || name == "narm_ctz32") {
            requireArity(expression, 1);
            NType actual = emitExpression(expression->args[0].get(), depth + 8u);
            if (actual.isFloat() || actual.isPointer()) failAt(expression->where, name + " requires an integer");
            if (name == "narm_bswap32") out_.reverseBytes(0, 0);
            if (name == "narm_rbit32" || name == "narm_ctz32") out_.reverseBits(0, 0);
            if (name == "narm_clz32" || name == "narm_ctz32") out_.countLeadingZeros(0, 0);
            return {BaseType::U32, 0};
        }
        if (name == "narm_umul32" || name == "narm_smul32" || name == "narm_mul_u64") {
            size_t count = name == "narm_mul_u64" ? 6u : 4u;
            requireArity(expression, count);
            rejectReadOnlyDestination(expression->args[count - 2u].get());
            rejectReadOnlyDestination(expression->args[count - 1u].get());
            uint32_t base = spillOffset(depth);
            for (size_t i = 0; i < count; ++i) {
                NType actual = emitExpression(expression->args[i].get(), depth + 8u + static_cast<unsigned>(i));
                bool output = i >= count - 2u;
                if (output ? (!actual.isPointer() || actual.pointers != 1u || actual.isArray() ||
                              (actual.base != BaseType::I32 && actual.base != BaseType::U32) || actual.function) :
                             (actual.isPointer() || actual.isFloat() || actual.isVoid()))
                    failAt(expression->args[i]->where, name + " expects integer inputs and pointers to 32-bit integer outputs");
                storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
            }
            addressFrame(4, base);
            if (count == 4u) {
                out_.load(0, 4, 0); out_.load(1, 4, 4);
                out_.load(2, 4, 8); out_.load(3, 4, 12);
                out_.multiplyLong(0, 1, 0, 1, name == "narm_smul32");
            } else {
                out_.load(0, 4, 0); out_.load(1, 4, 8);
                out_.multiplyLong(2, 3, 0, 1, false);
                out_.movReg(12, 2);
                out_.load(2, 4, 4);
                out_.multiplyAdd(3, 2, 1, 3);
                out_.load(2, 4, 12);
                out_.multiplyAdd(1, 0, 2, 3);
                out_.movReg(0, 12);
                out_.load(2, 4, 16); out_.load(3, 4, 20);
            }
            // Inputs and output addresses are all captured before either
            // store. Aliased outputs are defined to receive low then high.
            out_.store(0, 2); out_.store(1, 3);
            return {BaseType::Void, 0};
        }
        if (name == "memcpy" || name == "memmove" || name == "memset") {
            requireArity(expression, 3);
            rejectReadOnlyDestination(expression->args[0].get());
            uint32_t base = spillOffset(depth);
            for (unsigned i = 0; i < 3u; ++i) {
                NType actual = emitExpression(expression->args[i].get(), depth + 8u + i);
                bool pointer = i == 0u || (i == 1u && name != "memset");
                if (pointer ? !actual.isPointer() : (actual.isPointer() || actual.isFloat()))
                    failAt(expression->args[i]->where, "invalid " + name + " argument type");
                storeFrame(0, base + i * 4u);
            }
            addressFrame(4, base);
            out_.load(0, 4, 0); out_.load(1, 4, 4); out_.load(2, 4, 8);
            memoryHelpers_.insert(name);
            out_.call(".builtin." + name);
            return {BaseType::Void, 1};
        }
        if (name == "vmByteAddress") {
            requireArity(expression, 1);
            emitExpression(expression->args[0].get(), depth + 1u);
            return {BaseType::U32, 0};
        }
        if (name == "narm_yield") { requireArity(expression, 0); return emitService(expression, depth, 0, BaseType::I32); }
        if (name == "narm_millis") { requireArity(expression, 0); return emitService(expression, depth, 1, BaseType::U32); }
        if (name == "narm_micros") { requireArity(expression, 0); return emitService(expression, depth, 2, BaseType::U32); }
        if (name == "narm_random_u32") { requireArity(expression, 0); return emitService(expression, depth, 3, BaseType::U32); }
        if (name == "narm_sleep_ms") { requireArity(expression, 1); return emitService(expression, depth, 4, BaseType::I32); }
        if (name == "narm_get_pid") {
            requireArity(expression, 0);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 10);
            return emitService(expression, depth, 8, BaseType::U32);
        }
        if (name == "narm_has_focus") {
            requireArity(expression, 0);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 10);
            return emitService(expression, depth, 9, BaseType::I32);
        }
        if (name == "narm_get_run_mode") {
            requireArity(expression, 0);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 10);
            return emitService(expression, depth, 10, BaseType::I32);
        }
        if (name == "narm_get_effective_run_mode") {
            requireArity(expression, 0);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 10);
            return emitService(expression, depth, 11, BaseType::I32);
        }
        if (name == "narm_poll_system_event") {
            requireArity(expression, 0);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 10);
            return emitService(expression, depth, 12, BaseType::I32);
        }
        if (name == "narm_run_program") {
            requireArity(expression, 2);
            capabilitiesLow_ |= kFileCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 9);
            return emitService(expression, depth, 5, BaseType::I32);
        }
        if (name == "narm_spawn_program") {
            requireArity(expression, 2);
            capabilitiesLow_ |= kFileCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 11);
            return emitService(expression, depth, 13, BaseType::I32);
        }
        if (name == "narm_spawn_background") {
            requireArity(expression, 2);
            capabilitiesLow_ |= kFileCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 21);
            return emitService(expression, depth, 0x0013, BaseType::I32);
        }
        if (name == "narm_code_write") {
            requireArity(expression, 3);
            for (unsigned i = 0; i < 3u; ++i) {
                Expr* arg = expression->args[i].get();
                const NType type = inferExpressionType(arg).decayed();
                const bool nullPointer = arg->kind == ExprKind::Constant && !arg->value && !type.isFloat();
                if (i < 2u ? (!type.isPointer() && !nullPointer) :
                    (type.isPointer() || type.isFloat() || type.isVoid() ||
                     type.base == BaseType::Struct || type.base == BaseType::Union))
                    failAt(arg->where, "narm_code_write expects two pointers and an integer byte count");
            }
            apiMinor_ = std::max(apiMinor_, kCodeWriteApiMinor);
            return emitService(expression, depth, 0x0014, BaseType::I32);
        }
        if (name == "narm_get_program_path") {
            requireArity(expression, 3);
            apiMinor_ = std::max<uint16_t>(apiMinor_, 14);
            return emitService(expression, depth, 0x0011, BaseType::I32);
        }
        if (name == "narm_usb_storage_enable") {
            requireArity(expression, 0);
            capabilitiesLow_ |= kUsbStorageCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 12);
            return emitService(expression, depth, 14, BaseType::I32);
        }
        if (name == "narm_usb_storage_disable") {
            requireArity(expression, 0);
            capabilitiesLow_ |= kUsbStorageCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 12);
            return emitService(expression, depth, 15, BaseType::I32);
        }
        if (name == "narm_usb_storage_status") {
            requireArity(expression, 0);
            capabilitiesLow_ |= kUsbStorageCapability;
            apiMinor_ = std::max<uint16_t>(apiMinor_, 12);
            return emitService(expression, depth, 16, BaseType::I32);
        }
        if (name == "narm_sin") { requireArity(expression, 1); return emitFloatService(expression, depth, 6); }
        if (name == "narm_cos") { requireArity(expression, 1); return emitFloatService(expression, depth, 7); }
        if (name == "narm_exit") {
            requireArity(expression, 1);
            emitConvertedExpression(expression->args[0].get(),{BaseType::I32,0},depth+8u);
            out_.movReg(1, 0);
            out_.movReg(4, 10);
            out_.load(4, 4, 8);
            out_.load(4, 4, 24);
            out_.movReg(0, 10);
            out_.blx(4);
            out_.movImm(0, 0);
            return {BaseType::Void, 0};
        }
        if (name == "narm_audio_status") {
            requireArity(expression, 0);
            return emitAudioDirect(expression, depth, 8, BaseType::U32);
        }
        if (name == "narm_audio_ready") {
            requireArity(expression, 0);
            emitAudioDirect(expression, depth, 8, BaseType::U32);
            out_.movImm(1, 3u);
            out_.bitAnd(0, 1);
            out_.cmpImm(0, 3u);
            setBoolean(0);
            return {BaseType::I32, 0};
        }
        if (name == "narm_audio_voices") {
            requireArity(expression, 2);
            return emitAudioDirect(expression, depth, 12, BaseType::I32);
        }
        if (name == "narm_audio_underruns") {
            requireArity(expression, 0);
            return emitAudioDirect(expression, depth, 16, BaseType::U32);
        }
        if (name == "narm_storage_mount")
            return emitFileSubmit(expression, depth, 0x0000u, {BuiltinArgKind::U32});
        if (name == "narm_file_exists")
            return emitFileSubmit(expression, depth, 0x0001u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32});
        if (name == "narm_file_create")
            return emitFileSubmit(expression, depth, 0x0002u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32});
        if (name == "narm_file_delete")
            return emitFileSubmit(expression, depth, 0x0003u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32});
        if (name == "narm_file_rename")
            return emitFileSubmit(expression, depth, 0x0004u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::Pointer,
                                   BuiltinArgKind::U32});
        if (name == "narm_file_size")
            return emitFileSubmit(expression, depth, 0x0005u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32,
                                   BuiltinArgKind::Pointer});
        if (name == "narm_file_read")
            return emitFileSubmit(expression, depth, 0x0006u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::Pointer,
                                   BuiltinArgKind::U32, BuiltinArgKind::U32,
                                   BuiltinArgKind::U32});
        if (name == "narm_file_write")
            return emitFileSubmit(expression, depth, 0x0007u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::Pointer,
                                   BuiltinArgKind::U32, BuiltinArgKind::U32,
                                   BuiltinArgKind::U32});
        if (name == "narm_dir_make")
            return emitFileSubmit(expression, depth, 0x0008u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32});
        if (name == "narm_dir_delete")
            return emitFileSubmit(expression, depth, 0x0009u,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32});
        if (name == "narm_dir_entry")
            return emitFileSubmit(expression, depth, 0x000au,
                                  {BuiltinArgKind::Pointer, BuiltinArgKind::U32,
                                   BuiltinArgKind::Pointer, BuiltinArgKind::U32,
                                   BuiltinArgKind::Pointer, BuiltinArgKind::Pointer,
                                   BuiltinArgKind::U32});
        if (name == "narm_file_open")
            return emitOpenFileSubmit(expression, depth, 0x000bu,
                                      {BuiltinArgKind::Pointer, BuiltinArgKind::U32,
                                       BuiltinArgKind::U32});
        if (name == "narm_file_read_open")
            return emitOpenFileSubmit(expression, depth, 0x000cu,
                                      {BuiltinArgKind::U32, BuiltinArgKind::Pointer,
                                       BuiltinArgKind::U32, BuiltinArgKind::U32});
        if (name == "narm_file_write_open")
            return emitOpenFileSubmit(expression, depth, 0x000du,
                                      {BuiltinArgKind::U32, BuiltinArgKind::Pointer,
                                       BuiltinArgKind::U32, BuiltinArgKind::U32});
        if (name == "narm_file_sync")
            return emitOpenFileSubmit(expression, depth, 0x000eu, {BuiltinArgKind::U32});
        if (name == "narm_file_close")
            return emitOpenFileSubmit(expression, depth, 0x000fu, {BuiltinArgKind::U32});
        if (name == "narm_gpu_submit") return emitGpuSubmit(expression, depth);
        if (const auto* builtin = gpuBuiltin(name)) return emitGpuSubmit(expression, depth, builtin);
        if (name == "narm_key_down") { requireArity(expression, 1); return emitKeyboardKeyDown(expression, depth); }
        if (name == "narm_ps2_key_down") { requireArity(expression, 2); return emitKeyboardPs2KeyDown(expression, depth); }
        if (name == "narm_next_key_event") { requireArity(expression, 4); return emitKeyboardNextEvent(expression, depth); }
        if (name == "narm_mouse_get_state") { requireArity(expression, 1); return emitMouse(expression, depth, 8, true); }
        if (name == "narm_mouse_poll_event") { requireArity(expression, 1); return emitMouse(expression, depth, 12, true); }
        if (name == "narm_mouse_read_motion") { requireArity(expression, 1); return emitMouse(expression, depth, 16, true); }
        if (name == "narm_mouse_set_cursor_visible") { requireArity(expression, 1); return emitMouse(expression, depth, 20, false); }
        if (name == "narm_mouse_set_relative_mode") { requireArity(expression, 1); return emitMouse(expression, depth, 24, false); }
        if (name == "narm_mouse_dropped_events") { requireArity(expression, 0); return emitMouse(expression, depth, 28, false); }
        failAt(expression->where, "unknown NARM builtin '" + name + "'");
    }

    NType emitMouse(Expr* expression, unsigned depth, uint32_t functionOffset, bool pointerArgument) {
        capabilitiesLow_ |= kMouseCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 13);
        imports_.insert({kMouseInterface, 1});
        const uint32_t base = spillOffset(depth);
        if (!expression->args.empty()) {
            NType actual = emitExpression(expression->args[0].get(), depth + 8u);
            if (pointerArgument) {
                if (!actual.isPointer()) failAt(expression->args[0]->where, "mouse output argument must be a pointer");
            } else convertValue(actual, {BaseType::U32, 0}, expression->args[0]->where);
            storeFrame(0, base);
        }
        const std::string failed = newLabel("mouse_missing");
        const std::string done = newLabel("mouse_done");
        // Discover the extension without changing the stable context layout.
        out_.movReg(4, 10);
        out_.load(4, 4, 8);
        out_.load(4, 4, 28);
        out_.movReg(0, 10);
        out_.movImm(1, kMouseInterface);
        out_.movImm(2, 1);
        out_.movImm(3, 0);
        out_.blx(4);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, functionOffset);
        out_.movReg(0, 10);
        if (!expression->args.empty()) loadFrame(1, base);
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, functionOffset == 28 ? 0u : 0xffffffffu);
        out_.label(done);
        return {functionOffset == 28 ? BaseType::U32 : BaseType::I32, 0};
    }

    NType emitDeclaredBuiltinArgument(Expr* expression,size_t index,unsigned depth) {
        Function* declaration=findFunction(expression->text);
        if(declaration && index<declaration->params.size() && !declaration->params[index].type.isPointer())
            return emitConvertedExpression(expression->args[index].get(),declaration->params[index].type,depth);
        return emitExpression(expression->args[index].get(),depth);
    }

    NType emitService(Expr* expression, unsigned depth, uint32_t service, BaseType returnType) {
        imports_.insert({service, 1});
        uint32_t base = spillOffset(depth);
        for (size_t i = 0; i < expression->args.size(); ++i) {
            emitDeclaredBuiltinArgument(expression,i,depth+8u+static_cast<unsigned>(i));
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }
        out_.movReg(4, 10);
        out_.load(4, 4, 8);
        out_.load(4, 4, 16);
        out_.movReg(0, 10);
        out_.movImm(1, service);
        if (expression->args.empty()) out_.movImm(2, 0);
        else addressFrame(2, base);
        out_.movImm(3, static_cast<uint32_t>(expression->args.size()));
        out_.blx(4);
        return {returnType, 0};
    }

    NType emitFloatService(Expr* expression, unsigned depth, uint32_t service) {
        imports_.insert({service, 1});
        apiMinor_ = std::max<uint16_t>(apiMinor_, 9);
        uint32_t base = spillOffset(depth);
        emitConvertedExpression(expression->args[0].get(),{BaseType::F32,0},depth+8u);
        storeFrame(0, base);
        out_.movReg(4, 10);
        out_.load(4, 4, 8);
        out_.load(4, 4, 16);
        out_.movReg(0, 10);
        out_.movImm(1, service);
        addressFrame(2, base);
        out_.movImm(3, 1u);
        out_.blx(4);
        return {BaseType::F32, 0};
    }

    NType emitGpuSubmit(Expr* expression, unsigned depth, const GpuBuiltin* builtin = nullptr) {
        requireArity(expression, builtin ? builtin->argc : 3);
        capabilitiesLow_ |= kGpuCapability;
        // Interface 2.0 (API 1.22): protocol 0.4 draw records.
        apiMinor_ = std::max<uint16_t>(apiMinor_, 22);
        imports_.insert({kGpuInterface, 2});
        const uint32_t base = spillOffset(depth);
        const unsigned pointerMask = builtin ? builtin->pointerMask : 2u;
        for (size_t i = 0; i < expression->args.size(); ++i) {
            const NType expected = {BaseType::U32, static_cast<uint8_t>((pointerMask >> i) & 1u)};
            emitConvertedExpression(expression->args[i].get(), expected,
                                    depth + 8u + static_cast<unsigned>(i));
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }
        const std::string failed = newLabel("gpu_missing");
        const std::string done = newLabel("gpu_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 56); // NativeContextV1::gpu_api
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, 8); // NativeGpuApiV1::submit
        out_.movReg(0, 10);
        if (builtin) {
            out_.movImm(1, builtin->command);
            if (builtin->directWords) loadFrame(2, base);
            else if (builtin->argc) addressFrame(2, base);
            else out_.movImm(2, 0);
            out_.movImm(3, builtin->directWords ? builtin->directWords : builtin->argc);
        } else {
            addressFrame(2, base);
            out_.load(1, 2, 0);
            out_.load(3, 2, 8);
            out_.load(2, 2, 4);
        }
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, 0xfffffffdu); // NARM_SERVICE_ERR_CAPABILITY
        out_.label(done);
        return {BaseType::I32, 0};
    }

    // Audio interface 2.0 (API 1.20): status, voices(table, count) and
    // underruns are called directly through ctx->audio_api (context offset 60)
    // with up to two word arguments; a missing interface returns -1.
    NType emitAudioDirect(Expr* expression, unsigned depth,
                          uint32_t functionOffset, BaseType returnType) {
        capabilitiesLow_ |= kAudioCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 20);
        imports_.insert({kAudioInterface, 2});
        const uint32_t base = spillOffset(depth);
        for (size_t i = 0; i < expression->args.size(); ++i) {
            NType actual = emitExpression(expression->args[i].get(),
                                          depth + 8u + static_cast<unsigned>(i));
            convertValue(actual, {BaseType::U32, 0}, expression->args[i]->where);
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }
        const std::string failed = newLabel("audio_missing");
        const std::string done = newLabel("audio_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 60);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, functionOffset);
        out_.movReg(0, 10);
        if (expression->args.size() > 0) loadFrame(1, base);
        if (expression->args.size() > 1) loadFrame(2, base + 4u);
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, 0xFFFFFFFFu);
        out_.label(done);
        return {returnType, 0};
    }

    NType emitFileSubmit(Expr* expression, unsigned depth,
                         uint32_t command,
                         const std::vector<BuiltinArgKind>& kinds) {
        requireArity(expression, kinds.size());
        capabilitiesLow_ |= kFileCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 7);
        imports_.insert({kFileInterface, 1});
        const uint32_t base = spillOffset(depth);
        for (size_t i = 0; i < expression->args.size(); ++i) {
            NType actual = emitExpression(expression->args[i].get(),
                                          depth + 8u + static_cast<unsigned>(i));
            convertValue(actual, builtinArgumentType(kinds[i]), expression->args[i]->where);
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }
        const std::string failed = newLabel("file_missing");
        const std::string done = newLabel("file_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 64);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, 8);
        out_.movReg(0, 10);
        out_.movImm(1, command);
        if (expression->args.empty()) out_.movImm(2, 0);
        else addressFrame(2, base);
        out_.movImm(3, static_cast<uint32_t>(expression->args.size()));
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, 0xFFFFFFFFu);
        out_.label(done);
        return {BaseType::I32, 0};
    }

    NType emitOpenFileSubmit(Expr* expression, unsigned depth, uint32_t command,
                             const std::vector<BuiltinArgKind>& kinds) {
        apiMinor_ = std::max<uint16_t>(apiMinor_, 23);
        return emitFileSubmit(expression, depth, command, kinds);
    }

    static NType builtinArgumentType(BuiltinArgKind kind) {
        switch (kind) {
            case BuiltinArgKind::U32: return {BaseType::U32, 0};
            case BuiltinArgKind::Pointer: return {BaseType::U32, 1};
        }
        return {BaseType::U32, 0};
    }

    NType emitKeyboardKeyDown(Expr* expression, unsigned depth) {
        capabilitiesLow_ |= kKeyboardCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 5);
        imports_.insert({kKeyboardInterface, 1});
        uint32_t base = spillOffset(depth);
        emitDeclaredBuiltinArgument(expression,0,depth+8u);
        storeFrame(0, base);

        std::string failed = newLabel("keyboard_missing");
        std::string done = newLabel("keyboard_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 52);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, 8);
        out_.movReg(0, 10);
        loadFrame(1, base);
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, 0xFFFFFFFFu);
        out_.label(done);
        return {BaseType::I32, 0};
    }

    NType emitKeyboardPs2KeyDown(Expr* expression, unsigned depth) {
        capabilitiesLow_ |= kKeyboardCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 9);
        imports_.insert({kKeyboardInterface, 1});
        uint32_t base = spillOffset(depth);
        for (size_t i = 0; i < 2u; ++i) {
            NType actual = emitExpression(expression->args[i].get(), depth + 8u + static_cast<unsigned>(i));
            convertValue(actual, {BaseType::U32, 0}, expression->args[i]->where);
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }

        std::string failed = newLabel("keyboard_missing");
        std::string done = newLabel("keyboard_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 52);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, 20);
        out_.movReg(0, 10);
        loadFrame(1, base);
        loadFrame(2, base + 4u);
        out_.blx(4);
        out_.branch(done);
        out_.label(failed);
        out_.movImm(0, 0xFFFFFFFFu);
        out_.label(done);
        return {BaseType::I32, 0};
    }

    NType emitKeyboardNextEvent(Expr* expression, unsigned depth) {
        capabilitiesLow_ |= kKeyboardCapability;
        apiMinor_ = std::max<uint16_t>(apiMinor_, 5);
        imports_.insert({kKeyboardInterface, 1});
        const uint32_t base = spillOffset(depth);
        const uint32_t eventBase = base + 16u;
        const uint32_t resultOffset = base + 28u;
        for (size_t i = 0; i < expression->args.size(); ++i) {
            emitDeclaredBuiltinArgument(expression,i,depth+8u+static_cast<unsigned>(i));
            storeFrame(0, base + static_cast<uint32_t>(i) * 4u);
        }

        std::string failed = newLabel("keyboard_missing");
        std::string copy = newLabel("keyboard_copy");
        std::string done = newLabel("keyboard_done");
        out_.movReg(0, 10);
        out_.load(0, 0, 52);
        out_.cmpImm(0, 0);
        out_.branchIf(0, failed);
        out_.load(4, 0, 12);
        out_.movReg(0, 10);
        addressFrame(1, eventBase);
        out_.blx(4);
        storeFrame(0, resultOffset);
        out_.cmpImm(0, 1);
        out_.branchIf(0, copy);
        out_.branch(done);

        out_.label(copy);
        loadFrame(1, base);
        loadFrame(2, eventBase);
        out_.movImm(3, 0xffffu);
        out_.bitAnd(2, 3);
        out_.store(2, 1);

        loadFrame(1, base + 4u);
        loadFrame(2, eventBase);
        out_.movImm(3, 16);
        out_.lsr(2, 3);
        out_.movImm(3, 0xffu);
        out_.bitAnd(2, 3);
        out_.store(2, 1);

        loadFrame(1, base + 8u);
        loadFrame(2, eventBase);
        out_.movImm(3, 24);
        out_.lsr(2, 3);
        out_.store(2, 1);

        loadFrame(1, base + 12u);
        loadFrame(2, eventBase + 4u);
        out_.store(2, 1);
        out_.branch(done);

        out_.label(failed);
        out_.movImm(0, 0xFFFFFFFFu);
        storeFrame(0, resultOffset);
        out_.label(done);
        loadFrame(0, resultOffset);
        return {BaseType::I32, 0};
    }
};

struct ImageOptions {
    std::string name;
    uint32_t stackBytes = 8192;
    uint32_t heapBytes = 4096;
    bool backgroundDefault = false;
};

static void put16(std::vector<uint8_t>& bytes, size_t offset, uint16_t value) {
    if (offset + 2u > bytes.size()) throw CompileError("internal error: NARM header write overflow");
    bytes[offset] = static_cast<uint8_t>(value);
    bytes[offset + 1u] = static_cast<uint8_t>(value >> 8);
}

static void put32(std::vector<uint8_t>& bytes, size_t offset, uint32_t value) {
    if (offset + 4u > bytes.size()) throw CompileError("internal error: NARM header write overflow");
    bytes[offset] = static_cast<uint8_t>(value);
    bytes[offset + 1u] = static_cast<uint8_t>(value >> 8);
    bytes[offset + 2u] = static_cast<uint8_t>(value >> 16);
    bytes[offset + 3u] = static_cast<uint8_t>(value >> 24);
}

static uint32_t crc32(const std::vector<uint8_t>& bytes) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t byte : bytes) {
        crc ^= byte;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t appendAligned(std::vector<uint8_t>& image, const std::vector<uint8_t>& payload,
                              uint32_t alignment) {
    if (payload.empty()) return 0;
    while (image.size() & (alignment - 1u)) image.push_back(0);
    uint32_t offset = static_cast<uint32_t>(image.size());
    image.insert(image.end(), payload.begin(), payload.end());
    return offset;
}

static std::vector<uint8_t> encodeRelocations(const std::vector<NativeRelocation>& relocations) {
    std::vector<uint8_t> bytes(relocations.size() * 12u, 0);
    for (size_t i = 0; i < relocations.size(); ++i) {
        size_t at = i * 12u;
        put32(bytes, at, relocations[i].patchOffset);
        put32(bytes, at + 4u, relocations[i].targetAddend);
        bytes[at + 8u] = relocations[i].patchSection;
        bytes[at + 9u] = relocations[i].targetSection;
        bytes[at + 10u] = relocations[i].kind;
    }
    return bytes;
}

static std::vector<uint8_t> encodeImports(const std::vector<NativeImport>& imports) {
    std::vector<uint8_t> bytes(imports.size() * 8u, 0);
    for (size_t i = 0; i < imports.size(); ++i) {
        size_t at = i * 8u;
        put32(bytes, at, imports[i].serviceId);
        put16(bytes, at + 4u, imports[i].minimumVersion);
    }
    return bytes;
}

static std::array<uint8_t, 16> makeBuildId(const NativeOutput& output, const std::string& name) {
    std::vector<uint8_t> material;
    for (const auto& code : output.code) material.insert(material.end(), code.begin(), code.end());
    material.insert(material.end(), output.roData.begin(), output.roData.end());
    material.insert(material.end(), output.data.begin(), output.data.end());
    material.insert(material.end(), output.fastData.begin(), output.fastData.end());
    // Changing a reservation can leave all the file-backed bytes identical.
    if (output.codeZeroBytes[1] || output.codeZeroBytes[2]) {
        const auto relocs = encodeRelocations(output.relocations);
        material.insert(material.end(), relocs.begin(), relocs.end());
        for (uint32_t bytes : output.codeZeroBytes) {
            material.resize(material.size() + 4u);
            put32(material, material.size() - 4u, bytes);
        }
    }
    material.insert(material.end(), name.begin(), name.end());
    std::array<uint8_t, 16> id{};
    uint32_t hashes[4] = {
        crc32(material),
        static_cast<uint32_t>(output.code[0].size()),
        static_cast<uint32_t>(output.data.size()) ^ output.bssBytes ^ output.fastBssBytes,
        0x4E434332u
    };
    for (size_t i = 0; i < 4; ++i) {
        id[i * 4u] = static_cast<uint8_t>(hashes[i]);
        id[i * 4u + 1u] = static_cast<uint8_t>(hashes[i] >> 8);
        id[i * 4u + 2u] = static_cast<uint8_t>(hashes[i] >> 16);
        id[i * 4u + 3u] = static_cast<uint8_t>(hashes[i] >> 24);
    }
    return id;
}

// Writes a NARM format 2 image (MPC-2350_Firmware/native_image.h).
static std::vector<uint8_t> buildImage(const NativeOutput& output, const ImageOptions& options) {
    const std::vector<uint8_t>& entryCode = output.code[0];
    if (entryCode.empty()) throw CompileError("NARM flash code must be nonempty");
    uint64_t codeBytes = 0;
    for (unsigned i = 0; i < kCodeSections; ++i) {
        if ((output.code[i].size() | output.codeZeroBytes[i]) & 1u)
            throw CompileError("NARM code must be halfword aligned");
        codeBytes += static_cast<uint64_t>(output.code[i].size()) + output.codeZeroBytes[i];
    }
    if (codeBytes > kMaxCodeBytes) throw CompileError("NARM code including RX reservations exceeds 4 MiB");
    if (options.stackBytes < 256u || (options.stackBytes & 7u) || options.stackBytes > 512u * 1024u)
        throw CompileError("--stack-bytes must be an 8-byte multiple from 256 through 524288");
    if (options.heapBytes > 2u * 1024u * 1024u || (options.heapBytes & 7u))
        throw CompileError("--heap-bytes must be an 8-byte multiple up to 2 MiB");
    if (options.name.size() > 255u) throw CompileError("NARM program name is longer than 255 bytes");
    const uint64_t dataBytes = static_cast<uint64_t>(output.data.size()) + output.bssBytes;
    const uint64_t fastBytes = static_cast<uint64_t>(output.fastData.size()) + output.fastBssBytes;
    if (codeBytes + output.roData.size() + dataBytes + fastBytes + options.heapBytes +
            options.stackBytes > UINT32_MAX)
        throw CompileError("NARM allocation exceeds the 32-bit address space");

    struct Section { uint8_t type; uint8_t flags; const std::vector<uint8_t>* bytes; uint32_t zeroBytes; };
    std::vector<Section> sections;
    sections.push_back({kSectionCodeFlash, 0, &output.code[0], 0});
    for (unsigned i = 1; i < kCodeSections; ++i)
        if (!output.code[i].empty() || output.codeZeroBytes[i])
            sections.push_back({static_cast<uint8_t>(kSectionCodeFlash + i), 0, &output.code[i],
                                output.codeZeroBytes[i]});
    if (!output.roData.empty()) sections.push_back({kSectionRodata, 0, &output.roData, 0});
    if (dataBytes) sections.push_back({kSectionData, 0, &output.data, output.bssBytes});
    if (fastBytes)
        sections.push_back({kSectionFastData,
                            static_cast<uint8_t>(output.fastDataPrefer ? kSectionFlagPrefer : 0u),
                            &output.fastData, output.fastBssBytes});

    std::vector<uint8_t> relocBytes = encodeRelocations(output.relocations);
    std::vector<uint8_t> importBytes = encodeImports(output.imports);
    std::vector<uint8_t> nameBytes(options.name.begin(), options.name.end());
    std::vector<uint8_t> image(kHeaderBytes, 0);
    const uint32_t sectionTableOffset = appendAligned(image, std::vector<uint8_t>(sections.size() * 16u, 0), 4);
    const uint32_t relocOffset = appendAligned(image, relocBytes, 4);
    const uint32_t importOffset = appendAligned(image, importBytes, 4);
    const uint32_t nameOffset = appendAligned(image, nameBytes, 1);
    for (size_t i = 0; i < sections.size(); ++i) {
        const Section& section = sections[i];
        const uint32_t fileBytes = static_cast<uint32_t>(section.bytes->size());
        const uint32_t fileOffset = fileBytes ? appendAligned(image, *section.bytes, 4) : 0u;
        const size_t at = sectionTableOffset + i * 16u;
        image[at] = section.type;
        image[at + 1u] = section.flags;
        put32(image, at + 4u, fileOffset);
        put32(image, at + 8u, fileBytes);
        put32(image, at + 12u, fileBytes + section.zeroBytes);
    }
    if (image.size() > 16u * 1024u * 1024u) throw CompileError("NARM image exceeds 16 MiB");

    image[0] = 'N'; image[1] = 'A'; image[2] = 'R'; image[3] = 'M';
    put16(image, 0x04, static_cast<uint16_t>(kHeaderBytes));
    image[0x06] = 2;
    image[0x07] = 0;
    put16(image, 0x08, 1);
    put16(image, 0x0A, 0);
    put32(image, 0x0C, kMachineArmv8mMainThumb2);
    put32(image, 0x10, kRequiredFlags |
                         (output.usesFpu ? (1u << 1) : 0u) |
                         (options.backgroundDefault ? kBackgroundDefaultFlag : 0u));
    put32(image, 0x14, static_cast<uint32_t>(image.size()));
    put32(image, 0x18, 0); // narm_entry is always first in flash code.
    put32(image, 0x1C, options.stackBytes);
    put32(image, 0x20, options.heapBytes);
    put32(image, 0x24, sectionTableOffset);
    put32(image, 0x28, static_cast<uint32_t>(sections.size()));
    put32(image, 0x2C, relocOffset);
    put32(image, 0x30, static_cast<uint32_t>(output.relocations.size()));
    put32(image, 0x34, importOffset);
    put32(image, 0x38, static_cast<uint32_t>(output.imports.size()));
    put16(image, 0x3C, 1);
    put16(image, 0x3E, output.apiMinor);
    put32(image, 0x40, output.capabilitiesLow);
    put32(image, 0x44, 0);
    put32(image, 0x4C, nameOffset);
    put32(image, 0x50, static_cast<uint32_t>(nameBytes.size()));
    std::array<uint8_t, 16> buildId = makeBuildId(output, options.name);
    std::copy(buildId.begin(), buildId.end(), image.begin() + 0x54);
    put32(image, kCrcOffset, 0);
    put32(image, kCrcOffset, crc32(image));
    return image;
}

static void narmccUsage(const char* argv0) {
    std::cerr << "NARMCC - Tiny-C to RP2350 NARM format 2 compiler\n"
              << "Usage: " << argv0 << " input.tc -o program.narm [options]\n"
              << "Options:\n"
              << "  -I path                 Add an include directory\n"
              << "  -DNAME[=value]          Define a preprocessor macro\n"
              << "  --name text             Set the image display name\n"
              << "  --stack-bytes bytes     Native stack size (default 8192)\n"
              << "  --heap-bytes bytes      Initial private heap (default 4096)\n"
              << "  --default-mode mode     AUTO mode policy: foreground (default) or background\n"
              << "  --text-out path         Also write raw Thumb-2 text for inspection\n"
              << "  --legacy-float-literals Treat unsuffixed floating literals as float (compatibility)\n"
              << "  --preemptive            Omit cooperative safepoint polls; requires firmware API 1.20+\n"
              << "  -O0                     Disable optimization (default; single-pass emitter)\n"
              << "  -O1                     Optimizing backend: IR, register allocation, loop opts, inlining\n"
              << "  -O2                     -O1 plus iterated front-end constant propagation\n"
              << "  -O3                     -O2 plus whole-program unreachable-function removal\n"
              << "  -h, --help              Show this help\n";
}

} // namespace narmcc

int main(int argc, char** argv) {
    using namespace narmcc;
    try {
        if (argc < 2) { narmccUsage(argv[0]); return 1; }
        std::string input;
        std::string outputPath;
        std::string textPath;
        ImageOptions options;
        unsigned optimizationLevel = 0;
        std::unordered_map<std::string, std::string> defines;
        std::vector<std::string> includePaths;

        auto parseU32 = [](const std::string& text, const char* option) -> uint32_t {
            size_t used = 0;
            unsigned long long value = std::stoull(text, &used, 0);
            if (used != text.size() || value > 0xFFFFFFFFull)
                throw CompileError(std::string("invalid value for ") + option + ": " + text);
            return static_cast<uint32_t>(value);
        };

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            auto needValue = [&](const char* option) -> std::string {
                if (i + 1 >= argc) throw CompileError(std::string("missing value after ") + option);
                return argv[++i];
            };
            if (arg == "-h" || arg == "--help") { narmccUsage(argv[0]); return 0; }
            if (arg == "-o") outputPath = needValue("-o");
            else if (arg == "--name") options.name = needValue("--name");
            else if (arg == "--stack-bytes") options.stackBytes = parseU32(needValue("--stack-bytes"), "--stack-bytes");
            else if (arg == "--heap-bytes") options.heapBytes = parseU32(needValue("--heap-bytes"), "--heap-bytes");
            else if (arg == "--default-mode") {
                std::string mode = needValue("--default-mode");
                if (mode == "foreground") options.backgroundDefault = false;
                else if (mode == "background") options.backgroundDefault = true;
                else throw CompileError("--default-mode must be foreground or background");
            }
            else if (arg == "--legacy-float-literals") legacyFloatLiterals=true;
            else if (arg == "--preemptive") preemptiveTarget=true;
            else if (arg == "--text-out") textPath = needValue("--text-out");
            else if (arg.rfind("-I", 0) == 0) includePaths.push_back(arg.size() == 2 ? needValue("-I") : arg.substr(2));
            else if (arg.rfind("-D", 0) == 0) {
                std::string definition = arg.size() == 2 ? needValue("-D") : arg.substr(2);
                size_t equals = definition.find('=');
                std::string name = definition.substr(0, equals);
                std::string value = equals == std::string::npos ? "1" : definition.substr(equals + 1);
                if (name.empty()) throw CompileError("empty -D macro name");
                defines[name] = value;
            } else if (arg.size() == 3 && arg[0] == '-' && arg[1] == 'O' && arg[2] >= '0' && arg[2] <= '3') {
                optimizationLevel = (unsigned)(arg[2] - '0');
            } else if (!arg.empty() && arg[0] == '-') throw CompileError("unknown option: " + arg);
            else if (input.empty()) input = arg;
            else throw CompileError("multiple input files given");
        }

        if (input.empty()) throw CompileError("no input file given");
        if (outputPath.empty()) outputPath = baseNameNoExt(input) + ".narm";
        if (options.name.empty()) options.name = baseNameNoExt(input);
        defines["__NARM__"] = "1";
        defines["__NARM_API_MAJOR__"] = "1";
        defines["__NARM_API_MINOR__"] = std::to_string(kCodeWriteApiMinor);

        std::string source = preprocessSourceFile(input, defines, includePaths);
        Lexer lexer(source, input);
        NativeParser parser(lexer.lexAll());
        Program program = parser.parse();
        NativeOptimizer optimizer(program, optimizationLevel);
        optimizer.run();
        NativeCodegen codegen(program, optimizationLevel);
        NativeOutput native = codegen.compile();
        std::vector<uint8_t> image = buildImage(native, options);
        writeBinary(outputPath, image);
        if (!textPath.empty()) writeBinary(textPath, native.code[0]);

        std::cout << "NARMCC compiled " << input << " -> " << outputPath
                  << " (" << image.size() << " bytes, imports " << native.imports.size()
                  << ", O" << optimizationLevel << ")\n"
                  << "  flash: code " << native.code[0].size() << ", const " << native.roData.size()
                  << "\n  psram: code " << native.code[1].size();
        if (native.codeZeroBytes[1]) std::cout << " + " << native.codeZeroBytes[1] << " RX reserved";
        std::cout << ", data " << native.data.size()
                  << ", bss " << native.bssBytes << ", heap " << options.heapBytes << "\n";
        if (!native.code[2].empty() || native.codeZeroBytes[2] || !native.code[3].empty() ||
            !native.fastData.empty() || native.fastBssBytes) {
            std::cout << "  sram:  code " << native.code[2].size();
            if (native.codeZeroBytes[2]) std::cout << " + " << native.codeZeroBytes[2] << " RX reserved";
            std::cout << " (+" << native.code[3].size()
                      << " preferred), data " << native.fastData.size() << ", bss "
                      << native.fastBssBytes
                      << (native.fastDataPrefer ? " (preferred)" : " (required)") << "\n";
        }
        return 0;
    } catch (const CompileError& error) {
        std::cerr << "narmcc error: " << error.what() << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "narmcc error: " << error.what() << '\n';
        return 1;
    }
}
