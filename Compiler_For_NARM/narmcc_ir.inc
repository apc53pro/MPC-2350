    // =====================================================================
    // NARMCC optimizing backend (-O2 and -O3).
    //
    // Functions are lowered from the AST to a control-flow graph of
    // three-address instructions over virtual registers, optimized, given
    // physical registers by an iterated-register-coalescing graph colorer
    // and selected into Thumb-2.  Anything this backend does not model
    // (wide scalars, most firmware built-ins, aggregate values, ...) throws
    // IrUnsupported during lowering; that function is then compiled by the
    // original single-pass emitter instead.  Both follow AAPCS32 softfp, so
    // functions from either backend call each other freely.
    // =====================================================================
    struct IrUnsupported { std::string reason; };
    [[noreturn]] static void irFail(const std::string& why) { throw IrUnsupported{why}; }

    enum IrOpc : uint8_t {
        I_NOP, I_IMM, I_COPY,
        // d = a op (b | imm); b may carry a constant shift (shType/shAmt)
        I_ADD, I_SUB, I_RSB, I_MUL, I_SDIV, I_UDIV, I_AND, I_ORR, I_EOR, I_BIC, I_LSL, I_LSR, I_ASR,
        I_NEG, I_MVN, I_SXTB, I_SXTH, I_UXTB, I_UXTH, I_CLZ, I_RBIT, I_REV,
        I_UBFX, I_SBFX,     // d = extract(a, lsb=imm, width=width)
        I_BFI,              // d = insert(d, b, lsb=imm, width=width) (d is read and written)
        I_MLA, I_MLS,       // d = c + a*b ; d = c - a*b
        I_SMMUL, I_UMULH,   // d = high word of signed / unsigned a*b
        I_SETCC,            // d = cmp(a, b|imm) cc ? 1 : 0
        I_SELECT,           // d = cmp(a, b|imm) cc ? c : e
        I_LOAD, I_STORE,    // [a (+obj) + imm] or [a + (b << shAmt)]; store value in c
        I_FRAMEADDR,        // d = sp + offset(obj) + imm
        I_CALL, I_SAFEPOINT, I_LEGACY,
        I_FADD, I_FSUB, I_FMUL, I_FDIV, I_FNEG, I_FABS, I_FSQRT,
        I_FIMM, I_ITOF_S, I_ITOF_U, I_FTOI_S, I_FTOI_U, I_TOF, I_FROMF,
        I_BR, I_CONDBR, I_RET, I_SWITCH   // I_SWITCH: a in [0, imm) selects table[a], else t2
    };

    // Physical registers are vregs 0..15 (r0..pc) and 16..47 (s0..s31).
    static constexpr int kPR0 = 0, kPR8 = 8, kPR9 = 9, kPR10 = 10, kPR11 = 11, kPR12 = 12, kPSP = 13, kPLR = 14;
    static constexpr int kPS0 = 16, kFirstVreg = 48;
    // Base registers of the global blocks: read-only data, data, fast data.
    static bool irGlobalBase(int r) { return r == kPR8 || r == kPR9 || r == kPR11; }
    enum : uint8_t { kCcEq = 0, kCcNe = 1, kCcHs = 2, kCcLo = 3, kCcMi = 4, kCcPl = 5, kCcHi = 8, kCcLs = 9,
                     kCcGe = 10, kCcLt = 11, kCcGt = 12, kCcLe = 13, kCcAl = 14 };

    struct IrInst {
        IrOpc op = I_NOP;
        int d = -1, a = -1, b = -1, c = -1, e = -1;
        int64_t imm = 0;
        uint8_t cc = kCcAl;
        uint8_t width = 4;      // memory access bytes or bit-field width
        bool sign = false;      // signed narrow load
        bool fcmp = false;      // compare is binary32
        bool vol = false;       // volatile access
        uint8_t shType = 0, shAmt = 0;  // shift applied to b (LSL/LSR/ASR = 0/1/2)
        uint8_t wb = 0;         // memory writeback: 1 post-indexed [a], #imm; 2 pre-indexed [a, #imm]!
        bool tst = false;       // compare is (a & (b|imm)) against zero
        int obj = -1;           // frame object for sp-relative addresses
        int t1 = -1, t2 = -1;   // branch targets
        int nargs = 0;          // call: register argument count
        bool hasResult = false; // call/ret: r0 carries a value
        std::string sym;        // direct call label
        std::vector<int> table; // I_SWITCH targets
        bool hasImm() const { return b < 0; }
    };

    struct IrBlock {
        std::vector<IrInst> ins;
        std::vector<int> succ, pred;
        int depth = 0;
        bool reachable = true;
    };

    struct IrVreg { bool fp = false; bool noSpill = false; int remat = -1; };
    struct IrFrameObj { uint32_t size = 4, align = 4; int32_t offset = -1; bool spill = false; bool incoming = false; uint32_t incomingWord = 0;
        bool scratch = false; };  // used only inside one I_LEGACY call: all of them overlay


    struct IrLegacyCall {
        Expr* e = nullptr;
        std::vector<int> slot;       // argument word in argsObj, or -1 to keep the original expression
        std::vector<NType> types;
        int argsObj = -1, scratchObj = -1;
        uint32_t scratchBytes = 0;
    };

    struct IrFunction {
        std::vector<IrLegacyCall> legacy;
        std::vector<IrBlock> blocks;
        std::vector<IrVreg> vregs;
        std::vector<IrFrameObj> objs;
        uint32_t outgoingBytes = 0;
        bool hasCalls = false;
        bool usesFp = false;
        std::set<std::string> helpers;
        std::set<NativeImport> imports;
        std::vector<int> paramIncoming;   // vreg receiving each incoming argument word
        int entryPollBlock = -1, entryPollCont = -1;
        int pollPointer = -1;
        std::vector<int> coldBlocks;
    };

    struct IrVal { int v = -1; NType t; };
    struct IrLv {
        bool reg = false;
        int vreg = -1;
        NType type;
        int base = -1, obj = -1, index = -1;
        int64_t off = 0;
        uint8_t shift = 0;
        bool vol = false;
    };

    // ------------------------------------------------------------ state
    IrFunction ir_;
    int irCur_ = 0;
    std::unordered_map<uint32_t, int> irLocalReg_;   // frame offset -> vreg
    std::unordered_map<uint32_t, int> irLocalObj_;   // frame offset -> frame object
    std::vector<int> irBreak_, irContinue_;
    std::vector<std::unordered_map<const Stmt*, int>> irSwitch_;
    std::unordered_map<std::string, int> irLabels_;
    std::set<std::string> irExposed_;

    int irNewVreg(bool fp = false) {
        ir_.vregs.push_back(IrVreg{fp});
        if (fp) ir_.usesFp = true;
        return static_cast<int>(ir_.vregs.size()) - 1;
    }
    bool irIsFp(int v) const { return v >= kPS0 && (v < kFirstVreg ? true : ir_.vregs[v].fp); }
    int irNewBlock() { ir_.blocks.emplace_back(); return static_cast<int>(ir_.blocks.size()) - 1; }
    bool irTerminated() const {
        const auto& ins = ir_.blocks[irCur_].ins;
        return !ins.empty() && (ins.back().op == I_BR || ins.back().op == I_CONDBR || ins.back().op == I_RET || ins.back().op == I_SWITCH);
    }
    IrInst& irEmit(const IrInst& inst) {
        if (irTerminated()) irCur_ = irNewBlock();  // unreachable code after a jump
        ir_.blocks[irCur_].ins.push_back(inst);
        return ir_.blocks[irCur_].ins.back();
    }
    void irBr(int target) {
        if (irTerminated()) return;
        IrInst i; i.op = I_BR; i.t1 = target; irEmit(i);
    }
    void irStartBlock(int block) { irBr(block); irCur_ = block; }

    int irImm(uint32_t value) {
        IrInst i; i.op = I_IMM; i.d = irNewVreg(); i.imm = value; irEmit(i); return i.d;
    }
    int irBinImm(IrOpc op, int a, int64_t value) {
        IrInst i; i.op = op; i.d = irNewVreg(); i.a = a; i.imm = static_cast<uint32_t>(value); irEmit(i); return i.d;
    }
    int irBin(IrOpc op, int a, int b) {
        IrInst i; i.op = op; i.d = irNewVreg(irIsFp(a) && op >= I_FADD); i.a = a; i.b = b; irEmit(i); return i.d;
    }
    int irUn(IrOpc op, int a, bool fpResult = false) {
        IrInst i; i.op = op; i.d = irNewVreg(fpResult); i.a = a; irEmit(i); return i.d;
    }
    void irCopy(int d, int a) {
        IrInst i; i.op = I_COPY; i.d = d; i.a = a; irEmit(i);
    }

    // ------------------------------------------------------------ types
    static bool irAggregate(const NType& t) {
        return !t.isPointer() && !t.isArray() && (t.base == BaseType::Struct || t.base == BaseType::Union);
    }
    static void irCheckScalar(const NType& t) {
        if (t.isWide()) irFail("wide scalar");
        if (irAggregate(t)) irFail("aggregate value");
        if (t.isVoid()) irFail("void value");
    }
    static void irRange(const NType& t, int64_t& lo, int64_t& hi) {
        switch (t.isPointer() ? BaseType::U32 : t.base) {
            case BaseType::I8: lo = -128; hi = 127; return;
            case BaseType::U8: lo = 0; hi = 255; return;
            case BaseType::I16: lo = -32768; hi = 32767; return;
            case BaseType::U16: lo = 0; hi = 65535; return;
            case BaseType::I32: lo = INT32_MIN; hi = INT32_MAX; return;
            default: lo = 0; hi = UINT32_MAX; return;
        }
    }

    // C conversion of a scalar value to target (mirrors convertValue).
    IrVal irConvert(IrVal value, const NType& target) {
        if (target.isVoid()) return {-1, target};
        irCheckScalar(target);
        irCheckScalar(value.t);
        if (value.t.isFloat32()) {
            if (target.isFloat32()) return {value.v, target};
            if (target.isPointer()) irFail("float to pointer");
            int f = irUn(target.isUnsigned() ? I_FTOI_U : I_FTOI_S, value.v, true);
            value = {irUn(I_FROMF, f), target.isUnsigned() ? NType{BaseType::U32, 0} : NType{BaseType::I32, 0}};
        } else if (target.isFloat32()) {
            if (value.t.isPointer()) irFail("pointer to float");
            int f = irUn(I_TOF, value.v, true);
            return {irUn(narmPromote(value.t).isUnsigned() ? I_ITOF_U : I_ITOF_S, f, true), target};
        }
        if (target.isPointer() || target.isArray()) return {value.v, target};
        const uint32_t bytes = target.scalarBytes();
        if (bytes == 4u) return {value.v, target};
        int64_t slo, shi, tlo, thi;
        irRange(value.t, slo, shi);
        irRange(target, tlo, thi);
        if (!value.t.isFloat() && slo >= tlo && shi <= thi && value.t.scalarBytes() < 4u) return {value.v, target};
        IrOpc op = bytes == 1u ? (target.base == BaseType::I8 ? I_SXTB : I_UXTB)
                               : (target.base == BaseType::I16 ? I_SXTH : I_UXTH);
        return {irUn(op, value.v), target};
    }

    // ------------------------------------------------------------ variables
    static bool irWideProduct(const Expr* e) {
        return (e->text == "narm_umul32" || e->text == "narm_smul32") ? e->args.size() == 4u
             : e->text == "narm_mul_u64" && e->args.size() == 6u;
    }
    static bool irProductOutput(const Expr* e) {
        return e->kind == ExprKind::Unary && e->text == "&" && e->lhs && e->lhs->kind == ExprKind::Variable;
    }
    void irCollectExposed(const Expr* e, bool address) {
        if (!e) return;
        if (e->kind == ExprKind::Variable && address) irExposed_.insert(e->text);
        bool child = address || (e->kind == ExprKind::Unary && e->text == "&");
        // &x.f and &a[i] expose the object; &p->f and &p[i] do not expose p.
        if (e->kind == ExprKind::Member) irCollectExposed(e->lhs.get(), e->postfix ? false : child);
        else if (e->kind == ExprKind::Index) {
            // &p[i] is pointer arithmetic on p; arrays are memory objects regardless
            irCollectExposed(e->lhs.get(), false);
            irCollectExposed(e->rhs.get(), false);
        } else {
            irCollectExposed(e->lhs.get(), e->kind == ExprKind::Unary && e->text == "&" ? true : false);
            irCollectExposed(e->rhs.get(), false);
        }
        irCollectExposed(e->third.get(), false);
        const bool wideProduct = e->kind == ExprKind::Call && irWideProduct(e);
        for (size_t i = 0; i < e->args.size(); ++i) {
            // narm_umul32(a, b, &lo, &hi) assigns lo and hi: they stay in registers.
            if (wideProduct && i + 2u >= e->args.size() && irProductOutput(e->args[i].get())) continue;
            irCollectExposed(e->args[i].get(), false);
        }
    }
    void irCollectExposed(const Stmt* s) {
        if (!s) return;
        irCollectExposed(s->init.get(), false); irCollectExposed(s->expr.get(), false);
        irCollectExposed(s->expr2.get(), false); irCollectExposed(s->expr3.get(), false);
        for (const auto& init : s->aggregateInitializers) irCollectExposed(init.value.get(), false);
        for (const auto& child : s->statements) irCollectExposed(child.get());
        irCollectExposed(s->body.get()); irCollectExposed(s->other.get());
    }

    bool irPromotable(const std::string& name, const NType& t) const {
        if (irExposed_.count(name) || t.volatileValue || t.isArray() || t.isWide() || irAggregate(t) || t.isVoid())
            return false;
        return true;
    }

    int irObject(uint32_t size, uint32_t align) {
        IrFrameObj o; o.size = std::max<uint32_t>(size, 1u); o.align = std::max<uint32_t>(align, 4u);
        ir_.objs.push_back(o);
        return static_cast<int>(ir_.objs.size()) - 1;
    }

    // Declare a local in both the legacy scope (type inference) and IR maps.
    void irDeclare(const std::string& name, const NType& type, uint32_t frameOffset, const Token& where) {
        VariableLocation location{type, false, frameOffset};
        declareLocal(name, location, where);
        if (irLocalReg_.count(frameOffset) || irLocalObj_.count(frameOffset)) return;
        if (irPromotable(name, type)) irLocalReg_[frameOffset] = irNewVreg(type.isFloat32());
        else irLocalObj_[frameOffset] = irObject(type.objectBytes(), type.alignment());
    }

    IrLv irVariableLv(const Expr* e) {
        VariableLocation location;
        if (!tryLookupVariable(e->text, location)) irFail("unknown variable");
        IrLv lv; lv.type = location.type; lv.vol = location.type.volatileValue;
        if (location.global) {
            if (location.rx) {
                lv.base = irLoad(irMemAt(kPR9, NType{BaseType::U32, 0}, location.offset)).v;
                return lv;
            }
            lv.base = location.base;
            lv.off = location.offset;
            return lv;
        }
        auto reg = irLocalReg_.find(location.offset);
        if (reg != irLocalReg_.end()) { lv.reg = true; lv.vreg = reg->second; return lv; }
        auto obj = irLocalObj_.find(location.offset);
        if (obj == irLocalObj_.end()) irFail("unmapped local");
        lv.base = kPSP; lv.obj = obj->second;
        return lv;
    }

    // Address of a memory lvalue as one register.
    int irAddressOf(const IrLv& lv) {
        if (lv.reg) irFail("address of register value");
        int addr = -1;
        if (lv.obj >= 0) {
            IrInst i; i.op = I_FRAMEADDR; i.d = irNewVreg(); i.obj = lv.obj; i.imm = lv.index >= 0 ? 0 : lv.off;
            irEmit(i); addr = i.d;
            if (lv.index < 0) return addr;
        } else addr = lv.base;
        if (lv.index >= 0) {
            IrInst i; i.op = I_ADD; i.d = irNewVreg(); i.a = addr; i.b = lv.index; i.shAmt = lv.shift; irEmit(i);
            addr = i.d;
            if (lv.obj >= 0) return lv.off ? irBinImm(I_ADD, addr, lv.off) : addr;
        }
        if (lv.off || irGlobalBase(addr)) return irBinImm(I_ADD, addr, lv.off);
        return addr;
    }

    // Fold "base + offset" into a memory lvalue whose address is a value.
    IrLv irMemAt(int base, const NType& type, int64_t off = 0) {
        IrLv lv; lv.base = base; lv.off = off; lv.type = type; lv.vol = type.volatileValue; return lv;
    }

    const AggregateField* irField(const NType& aggregate, const std::string& name) {
        if (aggregate.pointers || (aggregate.base != BaseType::Struct && aggregate.base != BaseType::Union))
            irFail("member of non-aggregate");
        const AggregateType* layout = findAggregate(aggregate.tag);
        if (!layout) irFail("unknown aggregate");
        for (const AggregateField& field : layout->fields) if (field.name == name) return &field;
        irFail("unknown member");
    }

    IrLv irLvalue(Expr* e) {
        switch (e->kind) {
            case ExprKind::Variable: return irVariableLv(e);
            case ExprKind::Unary:
                if (e->text == "*") {
                    IrVal p = irExpr(e->lhs.get());
                    if (!p.t.isPointer()) irFail("dereference of non-pointer");
                    NType t = p.t; --t.pointers;
                    if (p.t.pointerTargetsArray) t = p.t.elementType();
                    return irMemAt(p.v, t);
                }
                break;
            case ExprKind::Member: {
                IrLv lv;
                NType aggregate;
                if (e->postfix) {
                    IrVal p = irExpr(e->lhs.get());
                    if (!p.t.isPointer()) irFail("-> on non-pointer");
                    aggregate = p.t; --aggregate.pointers;
                    lv = irMemAt(p.v, aggregate);
                } else {
                    lv = irLvalue(e->lhs.get());
                    if (lv.reg) irFail("member of register value");
                    aggregate = lv.type;
                }
                const AggregateField* field = irField(aggregate, e->text);
                if (lv.index >= 0 && field->offset) { int a = irAddressOf(lv); lv = irMemAt(a, field->type); }
                lv.off += field->offset;
                lv.type = field->type;
                lv.vol = lv.vol || field->type.volatileValue;
                return lv;
            }
            case ExprKind::Index: {
                NType baseType = inferExpressionType(e->lhs.get());
                IrLv lv;
                NType element;
                if (baseType.isArray()) {
                    lv = irLvalue(e->lhs.get());
                    if (lv.reg) irFail("array in register");
                    element = baseType.elementType();
                } else {
                    IrVal p = irExpr(e->lhs.get());
                    if (!p.t.isPointer()) irFail("subscript of non-pointer");
                    element = p.t.elementType();
                    lv = irMemAt(p.v, element);
                }
                const uint32_t scale = element.objectBytes();
                NType indexType = inferExpressionType(e->rhs.get());
                if (indexType.isFloat() || indexType.isPointer()) irFail("bad index");
                if (e->rhs->kind == ExprKind::Constant && !e->rhs->type.isWide()) {
                    int64_t k = static_cast<int32_t>(static_cast<uint32_t>(e->rhs->value));
                    if (indexType.isUnsigned()) k = static_cast<uint32_t>(e->rhs->value);
                    if (lv.index >= 0) { int a = irAddressOf(lv); lv = irMemAt(a, element); }
                    lv.off += k * static_cast<int64_t>(scale);
                } else {
                    IrVal idx = irExpr(e->rhs.get());
                    irCheckScalar(idx.t);
                    if (lv.index >= 0 || (lv.base != kPSP && lv.off && lv.obj < 0) || irGlobalBase(lv.base)) {
                        int a = irAddressOf(lv); lv = irMemAt(a, element);
                    }
                    if (scale && !(scale & (scale - 1u)) && scale <= 8u) {
                        uint8_t shift = 0; while ((1u << shift) != scale) ++shift;
                        lv.index = idx.v; lv.shift = shift;
                    } else {
                        int scaled = irScale(idx.v, scale);
                        lv.index = scaled; lv.shift = 0;
                    }
                }
                lv.type = element;
                lv.vol = lv.vol || element.volatileValue;
                return lv;
            }
            default: break;
        }
        irFail("unsupported lvalue");
    }

    int irScale(int v, uint32_t scale) {
        if (scale == 1u) return v;
        if (scale && !(scale & (scale - 1u))) {
            uint8_t s = 0; while ((1u << s) != scale) ++s;
            return irBinImm(I_LSL, v, s);
        }
        return irMulImm(v, scale);
    }

    int irMulImm(int v, uint32_t k) {
        if (k == 0u) return irImm(0);
        if (k == 1u) return v;
        if (!(k & (k - 1u))) { uint8_t s = 0; while ((1u << s) != k) ++s; return irBinImm(I_LSL, v, s); }
        for (uint8_t s = 1; s < 31; ++s) {
            if (k == (1u << s) + 1u) {   // x + (x << s)
                IrInst i; i.op = I_ADD; i.d = irNewVreg(); i.a = v; i.b = v; i.shAmt = s; irEmit(i); return i.d;
            }
            if (k == (1u << s) - 1u) {   // (x << s) - x
                IrInst i; i.op = I_RSB; i.d = irNewVreg(); i.a = v; i.b = v; i.shAmt = s; irEmit(i); return i.d;
            }
        }
        return irBin(I_MUL, v, irImm(k));
    }

    IrVal irLoad(const IrLv& lv) {
        if (lv.reg) return {lv.vreg, lv.type};
        if (lv.type.isArray()) return {irAddressOf(lv), lv.type.decayed()};
        irCheckScalar(lv.type);
        const NType& t = lv.type;
        IrInst i; i.op = I_LOAD; i.vol = lv.vol;
        i.a = lv.base; i.obj = lv.obj; i.imm = lv.off; i.b = lv.index; i.shAmt = lv.shift;
        if (lv.index >= 0 && lv.obj >= 0) { i.a = irAddressOf(IrLv{false, -1, t, kPSP, lv.obj, -1, 0, 0, false}); i.obj = -1; }
        i.width = static_cast<uint8_t>(t.scalarBytes());
        i.sign = !t.bitWidth && !t.isPointer() && (t.base == BaseType::I8 || t.base == BaseType::I16);
        i.d = irNewVreg(t.isFloat32());
        irEmit(i);
        int v = i.d;
        if (t.bitWidth && (t.bitWidth != t.scalarBytes() * 8u || t.bitOffset != 0u)) {
            IrInst x; x.op = t.isUnsigned() ? I_UBFX : I_SBFX; x.d = irNewVreg(); x.a = v; x.imm = t.bitOffset; x.width = t.bitWidth;
            irEmit(x); v = x.d;
        }
        return {v, t};
    }

    void irStore(const IrLv& lv, int value) {
        if (lv.reg) { irCopy(lv.vreg, value); return; }
        const NType& t = lv.type;
        irCheckScalar(t);
        IrInst i; i.op = I_STORE; i.vol = lv.vol;
        i.a = lv.base; i.obj = lv.obj; i.imm = lv.off; i.b = lv.index; i.shAmt = lv.shift;
        if (lv.index >= 0 && lv.obj >= 0) { i.a = irAddressOf(IrLv{false, -1, t, kPSP, lv.obj, -1, 0, 0, false}); i.obj = -1; }
        i.width = static_cast<uint8_t>(t.scalarBytes());
        i.c = value;
        if (t.bitWidth) {
            // read-modify-write of the containing unit
            IrLv unit = lv; unit.type.bitWidth = 0; unit.type.bitOffset = 0;
            unit.type.base = t.scalarBytes() == 1u ? BaseType::U8 : t.scalarBytes() == 2u ? BaseType::U16 : BaseType::U32;
            // compute the address once so a dynamic index is evaluated once
            IrInst ld = i; ld.op = I_LOAD; ld.c = -1; ld.d = irNewVreg(); ld.sign = false;
            irEmit(ld);
            IrInst bfi; bfi.op = I_BFI; bfi.d = irNewVreg(); bfi.b = value; bfi.imm = t.bitOffset; bfi.width = t.bitWidth;
            irCopy(bfi.d, ld.d);
            irEmit(bfi);
            i.c = bfi.d;
        }
        irEmit(i);
    }

    // ------------------------------------------------------------ expressions
    static bool irIsZeroConstant(const Expr* e) {
        return e && e->kind == ExprKind::Constant && !e->type.isFloat() && !e->type.isWide() && e->value == 0u;
    }
    static bool irIntConstant(const Expr* e, uint32_t& value) {
        if (!e || e->kind != ExprKind::Constant || e->type.isFloat() || e->type.isWide()) return false;
        value = static_cast<uint32_t>(e->value);
        return true;
    }

    IrVal irToFloat(IrVal v) {
        if (v.t.isFloat32()) return v;
        return irConvert(v, NType{BaseType::F32, 0});
    }

    IrVal irExpr(Expr* e) {
        if (!e) irFail("missing expression");
        switch (e->kind) {
            case ExprKind::Constant: {
                if (e->type.isWide()) irFail("wide constant");
                if (e->type.isFloat32()) {
                    IrInst i; i.op = I_FIMM; i.d = irNewVreg(true); i.imm = static_cast<uint32_t>(e->value); irEmit(i);
                    return {i.d, e->type};
                }
                return {irImm(static_cast<uint32_t>(e->value)), e->type};
            }
            case ExprKind::StringLiteral:
                if (e->value >= stringOffsets_.size()) irFail("string layout");
                return {irBinImm(I_ADD, kPR8, stringOffsets_[e->value]), e->type.decayed()};
            case ExprKind::Variable: {
                VariableLocation location;
                if (!tryLookupVariable(e->text, location)) {
                    if (Function* function = findFunction(e->text)) return irFunctionAddress(*function);
                    irFail("unknown name");
                }
                IrLv lv = irVariableLv(e);
                return irLoad(lv);
            }
            case ExprKind::Unary: return irUnary(e);
            case ExprKind::Binary: return irBinary(e);
            case ExprKind::Conditional: return irConditional(e);
            case ExprKind::Assign: return irAssign(e);
            case ExprKind::Call: return irCall(e);
            case ExprKind::Index:
            case ExprKind::Member: {
                IrLv lv = irLvalue(e);
                return irLoad(lv);
            }
            case ExprKind::Cast: {
                if (e->type.isVoid()) { irExprDiscard(e->lhs.get()); return {-1, e->type}; }
                NarmConstant constant; uint64_t bits;
                if (narmEvaluateConstant(e->lhs.get(), constant) &&
                    narmConvertConstant(constant.bits, constant.type, e->type, bits) && !e->type.isWide()) {
                    if (e->type.isFloat32()) {
                        IrInst i; i.op = I_FIMM; i.d = irNewVreg(true); i.imm = static_cast<uint32_t>(bits); irEmit(i);
                        return {i.d, e->type};
                    }
                    irCheckScalar(e->type);
                    return {irImm(static_cast<uint32_t>(bits)), e->type};
                }
                return irConvert(irExpr(e->lhs.get()), e->type);
            }
            case ExprKind::IncDec: return irIncDec(e);
            case ExprKind::Sizeof: {
                NType type = inferExpressionType(e->lhs.get());
                return {irImm(type.objectBytes()), NType{BaseType::U32, 0}};
            }
        }
        irFail("unknown expression");
    }

    void irExprDiscard(Expr* e) {
        if (!e) return;
        NType t = inferExpressionType(e);
        if (t.isWide()) irFail("wide expression");
        if (e->kind == ExprKind::Call && t.isVoid()) { irCall(e); return; }
        if (e->kind == ExprKind::Cast && e->type.isVoid()) { irExprDiscard(e->lhs.get()); return; }
        if (irAggregate(t)) irFail("aggregate expression");
        irExpr(e);
    }

    IrVal irFunctionAddress(const Function& function) {
        auto found = functionPointerOffsets_.find(function.name);
        if (found == functionPointerOffsets_.end()) irFail("function address without GOT slot");
        IrInst i; i.op = I_LOAD; i.d = irNewVreg(); i.a = kPR9; i.imm = found->second; i.width = 4; irEmit(i);
        return {i.d, functionPointerType(function)};
    }

    IrVal irUnary(Expr* e) {
        const std::string& op = e->text;
        if (op == "&") {
            if (e->lhs->kind == ExprKind::Variable) {
                VariableLocation ignored;
                if (!tryLookupVariable(e->lhs->text, ignored))
                    if (Function* function = findFunction(e->lhs->text)) return irFunctionAddress(*function);
            }
            IrLv lv = irLvalue(e->lhs.get());
            NType t = lv.type;
            if (t.bitWidth) irFail("address of bit-field");
            ++t.pointers;
            return {irAddressOf(lv), t};
        }
        if (op == "*") return irLoad(irLvalue(e));
        IrVal v = irExpr(e->lhs.get());
        irCheckScalar(v.t);
        if (op == "+") return v.t.isFloat() ? v : IrVal{v.v, narmPromote(v.t)};
        if (op == "-") {
            if (v.t.isFloat32()) return {irUn(I_FNEG, v.v, true), v.t};
            if (v.t.isPointer()) irFail("negate pointer");
            return {irUn(I_NEG, v.v), narmPromote(v.t)};
        }
        if (op == "~") {
            if (v.t.isFloat() || v.t.isPointer()) irFail("~ on float");
            return {irUn(I_MVN, v.v), narmPromote(v.t)};
        }
        if (op == "!") {
            IrInst i; i.op = I_SETCC; i.d = irNewVreg(); i.a = v.v; i.imm = 0; i.cc = kCcEq; i.fcmp = v.t.isFloat32();
            irEmit(i);
            return {i.d, NType{BaseType::I32, 0}};
        }
        irFail("unary operator");
    }

    static bool irComparison(const std::string& op) {
        return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
    }
    static uint8_t irIntCond(const std::string& op, bool isUnsigned) {
        if (op == "==") return kCcEq;
        if (op == "!=") return kCcNe;
        if (op == "<") return isUnsigned ? kCcLo : kCcLt;
        if (op == ">") return isUnsigned ? kCcHi : kCcGt;
        if (op == "<=") return isUnsigned ? kCcLs : kCcLe;
        return isUnsigned ? kCcHs : kCcGe;
    }
    static uint8_t irFloatCond(const std::string& op) {
        if (op == "==") return kCcEq;
        if (op == "!=") return kCcNe;
        if (op == "<") return kCcMi;
        if (op == "<=") return kCcLs;
        if (op == ">") return kCcGt;
        return kCcGe;
    }
    static uint8_t irSwapCond(uint8_t cc) {
        switch (cc) {
            case kCcLt: return kCcGt; case kCcGt: return kCcLt; case kCcLe: return kCcGe; case kCcGe: return kCcLe;
            case kCcLo: return kCcHi; case kCcHi: return kCcLo; case kCcLs: return kCcHs; case kCcHs: return kCcLs;
            default: return cc;
        }
    }

    // A comparison as (cc, a, b|imm, fcmp).  Returns false if e is not a comparison.
    struct IrCompare { uint8_t cc; int a; int b; int64_t imm; bool fcmp; };
    bool irCompare(Expr* e, IrCompare& out) {
        if (e->kind != ExprKind::Binary || !irComparison(e->text)) return false;
        NType lt = inferExpressionType(e->lhs.get()), rt = inferExpressionType(e->rhs.get());
        if (lt.isWide() || rt.isWide()) irFail("wide compare");
        if (lt.isFloat32() || rt.isFloat32()) {
            if (lt.isPointer() || rt.isPointer()) irFail("float/pointer compare");
            IrVal l = irToFloat(irExpr(e->lhs.get()));
            out.fcmp = true; out.cc = irFloatCond(e->text); out.a = l.v;
            if (e->rhs->kind == ExprKind::Constant && rt.isFloat32() && (e->rhs->value & 0x7fffffffu) == 0u) {
                out.b = -1; out.imm = 0;
            } else out.b = irToFloat(irExpr(e->rhs.get())).v;
            return true;
        }
        const bool isUnsigned = narmPromote(lt).isUnsigned() || narmPromote(rt).isUnsigned();
        out.fcmp = false;
        out.cc = irIntCond(e->text, isUnsigned);
        uint32_t k;
        if (irIntConstant(e->lhs.get(), k) && !irIntConstant(e->rhs.get(), k)) {
            IrVal r = irExpr(e->rhs.get());
            irCheckScalar(r.t);
            out.a = r.v; out.b = -1; out.imm = static_cast<uint32_t>(e->lhs->value); out.cc = irSwapCond(out.cc);
            return true;
        }
        IrVal l = irExpr(e->lhs.get());
        irCheckScalar(l.t);
        out.a = l.v;
        if (irIntConstant(e->rhs.get(), k)) { out.b = -1; out.imm = k; }
        else { IrVal r = irExpr(e->rhs.get()); irCheckScalar(r.t); out.b = r.v; }
        return true;
    }

    void irCondBr(const IrCompare& c, int t, int f) {
        IrInst i; i.op = I_CONDBR; i.cc = c.cc; i.a = c.a; i.b = c.b; i.imm = c.imm; i.fcmp = c.fcmp; i.t1 = t; i.t2 = f;
        irEmit(i);
    }

    void irCond(Expr* e, int t, int f) {
        if (e->kind == ExprKind::Constant && !e->type.isFloat() && !e->type.isWide()) {
            irBr(static_cast<uint32_t>(e->value) ? t : f);
            return;
        }
        if (e->kind == ExprKind::Unary && e->text == "!") { irCond(e->lhs.get(), f, t); return; }
        if (e->kind == ExprKind::Binary && (e->text == "&&" || e->text == "||") && irRangeCheck(e, t, f)) return;
        if (e->kind == ExprKind::Binary && e->text == "&&") {
            int mid = irNewBlock();
            irCond(e->lhs.get(), mid, f);
            irCur_ = mid;
            irCond(e->rhs.get(), t, f);
            return;
        }
        if (e->kind == ExprKind::Binary && e->text == "||") {
            int mid = irNewBlock();
            irCond(e->lhs.get(), t, mid);
            irCur_ = mid;
            irCond(e->rhs.get(), t, f);
            return;
        }
        IrCompare c;
        if (irCompare(e, c)) { irCondBr(c, t, f); return; }
        IrVal v = irExpr(e);
        irCheckScalar(v.t);
        irCondBr(IrCompare{kCcNe, v.v, -1, 0, v.t.isFloat32()}, t, f);
    }

    // x < A || x > B  ->  (unsigned)(x - A) > B - A ;  x >= A && x <= B  ->  (unsigned)(x - A) <= B - A
    static bool irSameExpr(const Expr* a, const Expr* b) {
        if (!a || !b) return a == b;
        if (a->kind != b->kind || a->text != b->text || a->value != b->value || a->postfix != b->postfix) return false;
        if (a->kind == ExprKind::Cast && !sameNType(a->type, b->type)) return false;
        if (a->args.size() != b->args.size()) return false;
        for (size_t k = 0; k < a->args.size(); ++k) if (!irSameExpr(a->args[k].get(), b->args[k].get())) return false;
        return irSameExpr(a->lhs.get(), b->lhs.get()) && irSameExpr(a->rhs.get(), b->rhs.get()) && irSameExpr(a->third.get(), b->third.get());
    }

    bool irRangeCheck(Expr* e, int t, int f) {
        Expr* l = e->lhs.get(); Expr* r = e->rhs.get();
        if (l->kind != ExprKind::Binary || r->kind != ExprKind::Binary) return false;
        if (!l->lhs || !r->lhs || !irSameExpr(l->lhs.get(), r->lhs.get()) || !pureExpression(l->lhs.get()))
            return false;
        uint32_t a, b;
        if (!irIntConstant(l->rhs.get(), a) || !irIntConstant(r->rhs.get(), b)) return false;
        NType xt = inferExpressionType(l->lhs.get());
        if (xt.isFloat() || xt.isPointer() || xt.isWide() || xt.volatileValue || irAggregate(xt) || xt.isArray()) return false;
        NType at = inferExpressionType(l->rhs.get()), bt = inferExpressionType(r->rhs.get());
        const bool isUnsigned = narmPromote(xt).isUnsigned() || narmPromote(at).isUnsigned() || narmPromote(bt).isUnsigned();
        int64_t lo, hi;
        auto value = [&](uint32_t v) { return isUnsigned ? static_cast<int64_t>(v) : static_cast<int64_t>(static_cast<int32_t>(v)); };
        bool inside;
        if (e->text == "||" && l->text == "<" && r->text == ">") { lo = value(a); hi = value(b); inside = false; }
        else if (e->text == "||" && l->text == "<" && r->text == ">=") { lo = value(a); hi = value(b) - 1; inside = false; }
        else if (e->text == "&&" && l->text == ">=" && r->text == "<=") { lo = value(a); hi = value(b); inside = true; }
        else if (e->text == "&&" && l->text == ">=" && r->text == "<") { lo = value(a); hi = value(b) - 1; inside = true; }
        else return false;
        if (lo > hi) return false;
        IrVal x = irExpr(l->lhs.get());
        int shifted = lo ? irBinImm(I_SUB, x.v, static_cast<uint32_t>(lo)) : x.v;
        irCondBr(IrCompare{inside ? kCcLs : kCcHi, shifted, -1, static_cast<int64_t>(static_cast<uint32_t>(hi - lo)), false}, t, f);
        return true;
    }

    IrVal irBinary(Expr* e) {
        const std::string& op = e->text;
        if (op == "&&" || op == "||") {
            int r = irNewVreg();
            int t = irNewBlock(), f = irNewBlock(), join = irNewBlock();
            irCond(e, t, f);
            irCur_ = t; { IrInst i; i.op = I_IMM; i.d = r; i.imm = 1; irEmit(i); } irBr(join);
            irCur_ = f; { IrInst i; i.op = I_IMM; i.d = r; i.imm = 0; irEmit(i); } irBr(join);
            irCur_ = join;
            return {r, NType{BaseType::I32, 0}};
        }
        if (irComparison(op)) {
            IrCompare c; irCompare(e, c);
            IrInst i; i.op = I_SETCC; i.d = irNewVreg(); i.a = c.a; i.b = c.b; i.imm = c.imm; i.cc = c.cc; i.fcmp = c.fcmp;
            irEmit(i);
            return {i.d, NType{BaseType::I32, 0}};
        }
        NType lt = inferExpressionType(e->lhs.get()), rt = inferExpressionType(e->rhs.get());
        if (lt.isWide() || rt.isWide()) irFail("wide arithmetic");
        // constant on the left of a commutative operator: evaluate the other side, use an immediate
        uint32_t k;
        if (irIntConstant(e->lhs.get(), k) && !irIntConstant(e->rhs.get(), k) && !rt.isFloat() && !rt.isPointer() &&
            (op == "+" || op == "*" || op == "&" || op == "|" || op == "^" || op == "-")) {
            IrVal r = irExpr(e->rhs.get());
            irCheckScalar(r.t);
            NType common = narmArithmeticType(lt, rt);
            uint32_t lk = static_cast<uint32_t>(e->lhs->value);
            if (op == "-") return {irBinImm(I_RSB, r.v, lk), common};
            return irBinaryImm(op, r, lk, common);
        }
        IrVal l = irExpr(e->lhs.get());
        irCheckScalar(l.t);
        if (irIntConstant(e->rhs.get(), k) && !l.t.isFloat() && !rt.isFloat()) {
            if (l.t.isPointer() && (op == "+" || op == "-")) {
                int64_t scaled = static_cast<int64_t>(static_cast<int32_t>(k)) * l.t.elementType().objectBytes();
                if (rt.isUnsigned()) scaled = static_cast<int64_t>(k) * l.t.elementType().objectBytes();
                return {irBinImm(op == "+" ? I_ADD : I_SUB, l.v, scaled), l.t};
            }
            if (!l.t.isPointer()) {
                NType common = (op == "<<" || op == ">>") ? narmPromote(l.t) : narmArithmeticType(l.t, rt);
                return irBinaryImm(op, l, k, common);
            }
        }
        IrVal r = irExpr(e->rhs.get());
        irCheckScalar(r.t);
        return irBinaryValues(op, l, r);
    }

    IrVal irBinaryImm(const std::string& op, IrVal l, uint32_t k, const NType& common) {
        const bool isUnsigned = common.isUnsigned();
        if (op == "+") return {k ? irBinImm(I_ADD, l.v, k) : l.v, common};
        if (op == "-") return {k ? irBinImm(I_SUB, l.v, k) : l.v, common};
        if (op == "*") return {irMulImm(l.v, k), common};
        if (op == "&") return {irBinImm(I_AND, l.v, k), common};
        if (op == "|") return {k ? irBinImm(I_ORR, l.v, k) : l.v, common};
        if (op == "^") return {k ? irBinImm(I_EOR, l.v, k) : l.v, common};
        if (op == "<<") return {(k & 0xffu) == 0 ? l.v : (k < 32u ? irBinImm(I_LSL, l.v, k) : irBin(I_LSL, l.v, irImm(k))), common};
        if (op == ">>") {
            IrOpc sh = narmPromote(l.t).isUnsigned() ? I_LSR : I_ASR;
            if ((k & 0xffu) == 0) return {l.v, common};
            return {k < 32u ? irBinImm(sh, l.v, k) : irBin(sh, l.v, irImm(k)), common};
        }
        if (op == "/" || op == "%") {
            if (k == 0u) return {irBin(isUnsigned ? I_UDIV : I_SDIV, l.v, irImm(0)), common};
            if (op == "/") return {irDivImm(l.v, k, isUnsigned), common};
            if (isUnsigned && !(k & (k - 1u))) return {irBinImm(I_AND, l.v, k - 1u), common};
            int q = irDivImm(l.v, k, isUnsigned);
            IrInst i; i.op = I_MLS; i.d = irNewVreg(); i.a = q; i.b = irImm(k); i.c = l.v; irEmit(i);
            return {i.d, common};
        }
        irFail("binary operator " + op);
    }

    // Division by a constant: shifts for powers of two, multiply-high otherwise.
    int irDivImm(int x, uint32_t k, bool isUnsigned) {
        if (k == 1u) return x;
        if (isUnsigned) {
            if (!(k & (k - 1u))) { uint8_t s = 0; while ((1u << s) != k) ++s; return irBinImm(I_LSR, x, s); }
            if (k >= 0x80000000u) {  // quotient is 0 or 1
                IrInst i; i.op = I_SETCC; i.d = irNewVreg(); i.a = x; i.b = irImm(k); i.cc = kCcHs; irEmit(i); return i.d;
            }
            // find the smallest shift s with a 33-bit-or-less magic number
            for (unsigned s = 0; s < 32; ++s) {
                uint64_t m = ((uint64_t(1) << (32 + s)) + k - 1) / k;    // ceil(2^(32+s)/k)
                uint64_t err = m * k - (uint64_t(1) << (32 + s));
                if (err <= (uint64_t(1) << s)) {
                    if (m < (uint64_t(1) << 32)) {
                        IrInst i; i.op = I_UMULH; i.d = irNewVreg(); i.e = irNewVreg(); ir_.vregs[i.e].noSpill = true; i.a = x; i.b = irImm(static_cast<uint32_t>(m)); irEmit(i);
                        return s ? irBinImm(I_LSR, i.d, s) : i.d;
                    }
                    // 33-bit magic: q = (((x - t) >> 1) + t) >> (s-1), t = umulh(x, m - 2^32)
                    IrInst i; i.op = I_UMULH; i.d = irNewVreg(); i.e = irNewVreg(); ir_.vregs[i.e].noSpill = true; i.a = x; i.b = irImm(static_cast<uint32_t>(m)); irEmit(i);
                    int diff = irBin(I_SUB, x, i.d);
                    IrInst add; add.op = I_ADD; add.d = irNewVreg(); add.a = i.d; add.b = diff; add.shType = 1; add.shAmt = 1;
                    irEmit(add);
                    return s > 1 ? irBinImm(I_LSR, add.d, s - 1) : add.d;
                }
            }
            return irBin(I_UDIV, x, irImm(k));
        }
        const int32_t sk = static_cast<int32_t>(k);
        if (sk == -1) return irUn(I_NEG, x);
        uint32_t ak = sk < 0 ? 0u - k : k;
        if (ak && !(ak & (ak - 1u)) && ak != 0x80000000u) {
            uint8_t s = 0; while ((1u << s) != ak) ++s;
            // (x + ((x >> 31) >>> (32 - s))) >> s
            int sign = irBinImm(I_ASR, x, 31);
            IrInst add; add.op = I_ADD; add.d = irNewVreg(); add.a = x; add.b = sign; add.shType = 1; add.shAmt = static_cast<uint8_t>(32 - s);
            irEmit(add);
            int q = irBinImm(I_ASR, add.d, s);
            return sk < 0 ? irUn(I_NEG, q) : q;
        }
        if (ak < 2u || ak == 0x80000000u) return irBin(I_SDIV, x, irImm(k));
        // Hacker's Delight signed magic numbers
        const uint32_t two31 = 0x80000000u;
        uint32_t t = two31 + (static_cast<uint32_t>(sk) >> 31);
        uint32_t anc = t - 1u - t % ak;
        int p = 31;
        uint32_t q1 = two31 / anc, r1 = two31 - q1 * anc, q2 = two31 / ak, r2 = two31 - q2 * ak, delta;
        do {
            ++p;
            q1 *= 2u; r1 *= 2u; if (r1 >= anc) { ++q1; r1 -= anc; }
            q2 *= 2u; r2 *= 2u; if (r2 >= ak) { ++q2; r2 -= ak; }
            delta = ak - r2;
        } while (q1 < delta || (q1 == delta && r1 == 0u));
        int32_t magic = static_cast<int32_t>(q2 + 1u);
        if (sk < 0) magic = -magic;
        const int shift = p - 32;
        IrInst mh; mh.op = I_SMMUL; mh.d = irNewVreg(); mh.a = x; mh.b = irImm(static_cast<uint32_t>(magic)); irEmit(mh);
        int hi = mh.d;
        if (sk > 0 && magic < 0) hi = irBin(I_ADD, hi, x);
        if (sk < 0 && magic > 0) hi = irBin(I_SUB, hi, x);
        if (shift) hi = irBinImm(I_ASR, hi, shift);
        // add 1 if negative: q = hi - (hi >> 31)  ==  hi + (hi >>> 31)
        IrInst fix; fix.op = I_ADD; fix.d = irNewVreg(); fix.a = hi; fix.b = hi; fix.shType = 1; fix.shAmt = 31; irEmit(fix);
        return fix.d;
    }

    IrVal irBinaryValues(const std::string& op, IrVal l, IrVal r) {
        if (l.t.isFloat32() || r.t.isFloat32()) {
            if (l.t.isPointer() || r.t.isPointer()) irFail("float/pointer arithmetic");
            l = irToFloat(l); r = irToFloat(r);
            IrOpc fop = op == "+" ? I_FADD : op == "-" ? I_FSUB : op == "*" ? I_FMUL : op == "/" ? I_FDIV : I_NOP;
            if (fop == I_NOP) irFail("float operator " + op);
            IrInst i; i.op = fop; i.d = irNewVreg(true); i.a = l.v; i.b = r.v; irEmit(i);
            return {i.d, NType{BaseType::F32, 0}};
        }
        if ((op == "+" || op == "-") && l.t.isPointer() && !r.t.isPointer()) {
            int scaled = irScale(r.v, l.t.elementType().objectBytes());
            return {irBin(op == "+" ? I_ADD : I_SUB, l.v, scaled), l.t};
        }
        if (op == "+" && r.t.isPointer() && !l.t.isPointer()) {
            int scaled = irScale(l.v, r.t.elementType().objectBytes());
            return {irBin(I_ADD, r.v, scaled), r.t};
        }
        if (op == "-" && l.t.isPointer() && r.t.isPointer()) {
            int diff = irBin(I_SUB, l.v, r.v);
            uint32_t size = l.t.elementType().objectBytes();
            return {size > 1u ? irDivImm(diff, size, false) : diff, NType{BaseType::I32, 0}};
        }
        NType common = (op == "<<" || op == ">>") ? narmPromote(l.t) : narmArithmeticType(l.t, r.t);
        const bool isUnsigned = common.isUnsigned();
        IrOpc o = I_NOP;
        if (op == "+") o = I_ADD; else if (op == "-") o = I_SUB; else if (op == "*") o = I_MUL;
        else if (op == "&") o = I_AND; else if (op == "|") o = I_ORR; else if (op == "^") o = I_EOR;
        else if (op == "<<") o = I_LSL; else if (op == ">>") o = narmPromote(l.t).isUnsigned() ? I_LSR : I_ASR;
        else if (op == "/") o = isUnsigned ? I_UDIV : I_SDIV;
        else if (op == "%") {
            int q = irBin(isUnsigned ? I_UDIV : I_SDIV, l.v, r.v);
            IrInst i; i.op = I_MLS; i.d = irNewVreg(); i.a = q; i.b = r.v; i.c = l.v; irEmit(i);
            return {i.d, common};
        }
        if (o == I_NOP) irFail("binary operator " + op);
        return {irBin(o, l.v, r.v), common};
    }

    static bool irSimpleOperand(const Expr* e) {
        if (!e) return false;
        if (e->kind == ExprKind::Constant) return !e->type.isWide();
        if (e->kind == ExprKind::Variable) return true;
        if (e->kind == ExprKind::Cast) return irSimpleOperand(e->lhs.get());
        return false;
    }

    IrVal irConditional(Expr* e) {
        NType resultType = commonConditionalType(inferExpressionType(e->rhs.get()), inferExpressionType(e->third.get()));
        irCheckScalar(resultType);
        // Branch-free select for cheap side-effect-free arms.
        if (!resultType.isFloat() && irSimpleOperand(e->rhs.get()) && irSimpleOperand(e->third.get()) &&
            e->lhs->kind == ExprKind::Binary && irComparison(e->lhs->text) &&
            pureExpression(e->lhs.get())) {
            NType lt = inferExpressionType(e->lhs->lhs.get()), rt = inferExpressionType(e->lhs->rhs.get());
            if (!lt.isFloat() && !rt.isFloat() && !lt.isWide() && !rt.isWide()) {
                IrCompare c; irCompare(e->lhs.get(), c);
                IrVal tv = irConvert(irExpr(e->rhs.get()), resultType);
                IrVal fv = irConvert(irExpr(e->third.get()), resultType);
                IrInst i; i.op = I_SELECT; i.d = irNewVreg(); i.a = c.a; i.b = c.b; i.imm = c.imm; i.cc = c.cc;
                i.c = tv.v; i.e = fv.v; irEmit(i);
                return {i.d, resultType};
            }
        }
        int r = irNewVreg(resultType.isFloat32());
        int t = irNewBlock(), f = irNewBlock(), join = irNewBlock();
        irCond(e->lhs.get(), t, f);
        irCur_ = t; irCopy(r, irConvert(irExpr(e->rhs.get()), resultType).v); irBr(join);
        irCur_ = f; irCopy(r, irConvert(irExpr(e->third.get()), resultType).v); irBr(join);
        irCur_ = join;
        return {r, resultType};
    }

    IrVal irAssign(Expr* e) {
        rejectReadOnlyStore(e->lhs.get());
        NType lt = inferExpressionType(e->lhs.get());
        NType rt = inferExpressionType(e->rhs.get());
        if (lt.isWide() || rt.isWide()) irFail("wide assignment");
        IrLv lv = irLvalue(e->lhs.get());
        if (lv.type.isArray()) irFail("array assignment");
        irCheckScalar(lv.type);
        IrVal value;
        if (e->text == "=" || e->text.empty()) {
            value = irConvert(irExpr(e->rhs.get()), lv.type);
        } else {
            std::string op = e->text.substr(0, e->text.size() - 1u);
            IrVal current = irLoad(lv);
            if (lv.reg) { int snapshot = irNewVreg(irIsFp(current.v)); irCopy(snapshot, current.v); current.v = snapshot; }
            IrVal result;
            uint32_t k;
            if (irIntConstant(e->rhs.get(), k) && !current.t.isFloat()) {
                if (current.t.isPointer() && (op == "+" || op == "-")) {
                    int64_t scaled = static_cast<int64_t>(static_cast<int32_t>(k)) * current.t.elementType().objectBytes();
                    result = {irBinImm(op == "+" ? I_ADD : I_SUB, current.v, scaled), current.t};
                } else if (!current.t.isPointer()) {
                    NType common = (op == "<<" || op == ">>") ? narmPromote(current.t) : narmArithmeticType(current.t, rt);
                    result = irBinaryImm(op, current, k, common);
                } else irFail("pointer compound operator");
            } else {
                IrVal r = irExpr(e->rhs.get());
                irCheckScalar(r.t);
                result = irBinaryValues(op, current, r);
            }
            value = irConvert(result, lv.type);
        }
        irStore(lv, value.v);
        return {value.v, lv.type};
    }

    IrVal irIncDec(Expr* e) {
        rejectReadOnlyStore(e->lhs.get());
        IrLv lv = irLvalue(e->lhs.get());
        irCheckScalar(lv.type);
        if (lv.type.isArray()) irFail("array increment");
        IrVal current = irLoad(lv);
        int old = current.v;
        if (lv.reg && e->postfix) { old = irNewVreg(irIsFp(current.v)); irCopy(old, current.v); }
        int updated;
        const bool inc = e->text == "++";
        if (lv.type.isFloat32()) {
            IrInst one; one.op = I_FIMM; one.d = irNewVreg(true); one.imm = 0x3f800000u; irEmit(one);
            updated = irBin(inc ? I_FADD : I_FSUB, current.v, one.d);
        } else {
            uint32_t step = lv.type.isPointer() ? lv.type.elementType().objectBytes() : 1u;
            updated = irBinImm(inc ? I_ADD : I_SUB, current.v, step);
            updated = irConvert(IrVal{updated, narmPromote(lv.type)}, lv.type).v;
        }
        irStore(lv, updated);
        return {e->postfix ? old : updated, lv.type};
    }

    // ------------------------------------------------------------ calls
    IrVal irCall(Expr* e) {
        Function* callee = findFunction(e->text);
        const bool standardName = e->text == "sqrtf" || e->text == "sqrt" || e->text == "memcpy" ||
                                  e->text == "memmove" || e->text == "memset";
        if (isBuiltin(e->text) && !(standardName && callee && callee->defined)) return irBuiltin(e);
        std::shared_ptr<FunctionSignature> signature;
        int target = -1;
        if (callee) {
            if (!callee->defined) irFail("undefined callee");
        } else {
            IrVal t = irExpr(e->lhs.get());
            if (!t.t.function) irFail("call of non-function");
            signature = t.t.function;
            target = t.v;
        }
        const size_t parameterCount = callee ? callee->params.size() : signature->params.size();
        const bool variadic = callee ? callee->variadic : signature->variadic;
        if ((!variadic && e->args.size() != parameterCount) || (variadic && e->args.size() < parameterCount))
            irFail("argument count");
        std::vector<int> words;
        for (size_t i = 0; i < e->args.size(); ++i) {
            NType expected = i < parameterCount ? (callee ? callee->params[i].type : signature->params[i])
                                                : narmPromote(inferExpressionType(e->args[i].get()));
            if (i >= parameterCount && expected.isFloat32()) irFail("variadic float");
            if (expected.isWide()) irFail("wide argument");
            IrVal v = irConvert(irExpr(e->args[i].get()), expected);
            words.push_back(v.t.isFloat32() ? irUn(I_FROMF, v.v) : v.v);
        }
        NType returnType = callee ? callee->returnType : signature->returnType;
        if (returnType.isWide() || irAggregate(returnType)) irFail("wide return");
        const bool crossSection = callee && codeSection(*callee) != emittingSection_;
        if (callee && !crossSection && irInlinedInstructions_ < kIrInlineBudget && callee != function_) {
            if (std::shared_ptr<IrFunction> body = irInlineBody(*callee)) return irInlineCall(*body, words, returnType);
        }
        if (crossSection) target = irFunctionAddress(*callee).v;
        return irEmitCall(callee && !crossSection ? functionLabel(callee->name) : std::string(), target, words, returnType);
    }

    IrVal irEmitCall(const std::string& label, int target, const std::vector<int>& words, const NType& returnType) {
        for (size_t i = 4; i < words.size(); ++i) {
            IrInst s; s.op = I_STORE; s.a = kPSP; s.imm = static_cast<int64_t>((i - 4u) * 4u); s.c = words[i]; s.width = 4;
            irEmit(s);
        }
        if (words.size() > 4u) ir_.outgoingBytes = std::max<uint32_t>(ir_.outgoingBytes, alignUp(static_cast<uint32_t>(words.size() - 4u) * 4u, 8u));
        const size_t regs = std::min<size_t>(4u, words.size());
        for (size_t i = 0; i < regs; ++i) irCopy(kPR0 + static_cast<int>(i), words[i]);
        IrInst c; c.op = I_CALL; c.sym = label; c.a = target; c.nargs = static_cast<int>(regs);
        c.hasResult = !returnType.isVoid();
        irEmit(c);
        ir_.hasCalls = true;
        if (returnType.isVoid()) return {-1, returnType};
        int result = irNewVreg();
        irCopy(result, kPR0);
        if (returnType.isFloat32()) return {irUn(I_TOF, result, true), returnType};
        // AAPCS leaves narrow results unextended only for callers that do not
        // rely on it; NARMCC callees always return canonical values.
        return {result, returnType};
    }

    IrVal irBuiltin(Expr* e) {
        const std::string& name = e->text;
        if (name == "narm_sqrtf" || name == "sqrtf") {
            if (e->args.size() != 1u) irFail("arity");
            IrVal v = irConvert(irExpr(e->args[0].get()), NType{BaseType::F32, 0});
            return {irUn(I_FSQRT, v.v, true), NType{BaseType::F32, 0}};
        }
        if (name == "narm_bswap32" || name == "narm_rbit32" || name == "narm_clz32" || name == "narm_ctz32") {
            if (e->args.size() != 1u) irFail("arity");
            IrVal v = irExpr(e->args[0].get());
            if (v.t.isFloat() || v.t.isPointer() || v.t.isWide()) irFail("bit builtin type");
            int x = v.v;
            if (name == "narm_bswap32") x = irUn(I_REV, x);
            if (name == "narm_rbit32" || name == "narm_ctz32") x = irUn(I_RBIT, x);
            if (name == "narm_clz32" || name == "narm_ctz32") x = irUn(I_CLZ, x);
            return {x, NType{BaseType::U32, 0}};
        }
        if (irWideProduct(e)) {
            const size_t inputs = e->args.size() - 2u;
            int in[4];
            IrLv out[2];
            for (size_t i = 0; i < inputs; ++i) {
                NType t = inferExpressionType(e->args[i].get());
                if (t.isFloat() || t.isPointer() || t.isWide() || t.isVoid()) irFail("wide product input");
                IrVal v = irExpr(e->args[i].get());
                in[i] = irNewVreg();  // a later argument may change the variable
                irCopy(in[i], v.v);
            }
            for (size_t i = 0; i < 2u; ++i) {
                Expr* a = e->args[inputs + i].get();
                rejectReadOnlyDestination(a);
                NType t = inferExpressionType(a);
                if (!t.isPointer() || t.pointers != 1u || t.isArray() || t.function ||
                    (t.base != BaseType::I32 && t.base != BaseType::U32)) irFail("wide product output");
                if (irProductOutput(a)) out[i] = irLvalue(a->lhs.get());
                else {
                    IrVal v = irExpr(a);
                    int address = irNewVreg();
                    irCopy(address, v.v);
                    t.pointers = 0;
                    out[i] = irMemAt(address, t);
                }
            }
            const bool full = inputs == 4u;
            const int a = in[0], b = full ? in[2] : in[1];
            const int lo = irBin(I_MUL, a, b);
            int hi;
            if (name == "narm_smul32") hi = irBin(I_SMMUL, a, b);
            else {
                IrInst i; i.op = I_UMULH; i.d = irNewVreg(); i.e = irNewVreg(); ir_.vregs[i.e].noSpill = true;
                i.a = a; i.b = b; irEmit(i);
                hi = i.d;
            }
            if (full) {
                hi = irBin(I_ADD, hi, irBin(I_MUL, a, in[3]));
                hi = irBin(I_ADD, hi, irBin(I_MUL, in[1], b));
            }
            irStore(out[0], lo);
            irStore(out[1], hi);
            return {-1, NType{BaseType::Void, 0}};
        }
        if (name == "memcpy" || name == "memmove" || name == "memset") {
            if (e->args.size() != 3u) irFail("arity");
            rejectReadOnlyDestination(e->args[0].get());
            std::vector<int> words;
            for (unsigned i = 0; i < 3u; ++i) {
                IrVal v = irExpr(e->args[i].get());
                const bool pointer = i == 0u || (i == 1u && name != "memset");
                if (pointer ? !v.t.isPointer() : (v.t.isPointer() || v.t.isFloat() || v.t.isWide())) irFail("memory builtin type");
                words.push_back(v.v);
            }
            ir_.helpers.insert(name);
            irEmitCall(".builtin." + name, -1, words, NType{BaseType::Void, 0});
            return {words[0], NType{BaseType::Void, 1}};
        }
        return irLegacyBuiltin(e);
    }

    // Firmware services and other built-ins without a native IR form: the
    // arguments are computed here into a frame area, then the original
    // single-pass emitter generates the service call against that area (via
    // r7) at this point of the instruction stream.  It is modeled as a call
    // clobbering r0-r5, r7, r12, lr and s0-s15.
    IrVal irLegacyBuiltin(Expr* e) {
        NType rt = inferExpressionType(e);
        if (rt.isWide() || irAggregate(rt)) irFail("wide built-in result");
        IrLegacyCall call;
        call.e = e;
        std::vector<int> values;
        unsigned slots = 0;
        for (size_t k = 0; k < e->args.size(); ++k) {
            Expr* a = e->args[k].get();
            if ((a->kind == ExprKind::Constant && !a->type.isWide()) || a->kind == ExprKind::StringLiteral) {
                call.slot.push_back(-1); call.types.push_back(NType{}); values.push_back(-1);
                continue;
            }
            NType t = inferExpressionType(a);
            if (t.isWide() || irAggregate(t) || t.isVoid()) irFail("wide built-in argument");
            IrVal v = irExpr(a);
            irCheckScalar(v.t);
            call.slot.push_back(static_cast<int>(slots++));
            call.types.push_back(v.t);
            values.push_back(v.v);
        }
        if (slots) call.argsObj = irObject(slots * 4u, 4u);
        call.scratchBytes = (expressionScratchSlots(e) + 4u) * 8u;
        call.scratchObj = irObject(call.scratchBytes, 8u);
        ir_.objs[call.scratchObj].scratch = true;
        for (size_t k = 0; k < values.size(); ++k) {
            if (call.slot[k] < 0) continue;
            IrInst s; s.op = I_STORE; s.a = kPSP; s.obj = call.argsObj; s.imm = call.slot[k] * 4; s.c = values[k]; s.width = 4;
            irEmit(s);
        }
        IrInst l; l.op = I_LEGACY; l.imm = static_cast<int64_t>(ir_.legacy.size());
        ir_.legacy.push_back(call);
        irEmit(l);
        ir_.hasCalls = true;
        if (rt.isVoid()) return {-1, rt};
        int r = irNewVreg();
        irCopy(r, kPR0);
        if (rt.isFloat32()) return {irUn(I_TOF, r, true), rt};
        return {r, rt};
    }



    // ------------------------------------------------------------ inlining
    // Small non-recursive callees are lowered once (per text section) and their
    // control-flow graph is spliced into the caller: arguments become copies,
    // returns become branches, and the callee's entry poll is dropped because
    // the caller polls.  Calls inside the inlined body stay ordinary calls.
    std::map<std::string, std::shared_ptr<IrFunction>> irInlineCache_;
    std::vector<std::string> irInlineStack_;
    size_t irInlinedInstructions_ = 0;
    static constexpr size_t kIrInlineLimit = 40, kIrInlineBudget = 600;

    static size_t irInstructionCount(const IrFunction& f) {
        size_t n = 0;
        for (const auto& b : f.blocks) n += b.ins.size();
        return n;
    }

    std::shared_ptr<IrFunction> irInlineBody(Function& callee) {
        if (optimizationLevel_ < 1 || std::getenv("NARMCC_NO_INLINE")) return nullptr;
        if (!callee.defined || callee.variadic || !callee.body) return nullptr;
        for (const std::string& name : irInlineStack_) if (name == callee.name) return nullptr;
        if (irInlineStack_.size() > 3u) return nullptr;
        const std::string key = callee.name + "@" + codeSectionName(emittingSection_);
        auto cached = irInlineCache_.find(key);
        if (cached != irInlineCache_.end()) return cached->second;
        // save the caller's lowering state
        IrFunction savedIr = std::move(ir_);
        int savedCur = irCur_;
        auto savedLocalReg = std::move(irLocalReg_);
        auto savedLocalObj = std::move(irLocalObj_);
        auto savedBreak = std::move(irBreak_), savedContinue = std::move(irContinue_);
        auto savedSwitch = std::move(irSwitch_);
        auto savedLabels = std::move(irLabels_);
        auto savedExposed = std::move(irExposed_);
        auto savedCold = std::move(irCold_);
        auto savedPre = std::move(irPreheaders_);
        int savedPoll = irPollPointer_, savedEntry = irEntryPollBlock_;
        auto savedScopes = std::move(scopes_);
        Function* savedFunction = function_;
        std::shared_ptr<IrFunction> result;
        irInlineStack_.push_back(callee.name);
        bool recursive = false;
        try {
            function_ = &callee;
            scopes_.clear();
            irLowerFunction(callee);
            // only small bodies; the 3 poll-pointer setup instructions are free
            recursive = false;
            for (const auto& b : ir_.blocks)
                for (const auto& i : b.ins)
                    if (i.op == I_CALL && i.sym == functionLabel(callee.name)) recursive = true;
            if (!recursive && irInstructionCount(ir_) <= kIrInlineLimit + 3u) result = std::make_shared<IrFunction>(std::move(ir_));
        } catch (const IrUnsupported&) {
        } catch (const CompileError&) {
        }
        irInlineStack_.pop_back();
        ir_ = std::move(savedIr);
        irCur_ = savedCur;
        irLocalReg_ = std::move(savedLocalReg); irLocalObj_ = std::move(savedLocalObj);
        irBreak_ = std::move(savedBreak); irContinue_ = std::move(savedContinue);
        irSwitch_ = std::move(savedSwitch); irLabels_ = std::move(savedLabels);
        irExposed_ = std::move(savedExposed); irCold_ = std::move(savedCold); irPreheaders_ = std::move(savedPre);
        irPollPointer_ = savedPoll; irEntryPollBlock_ = savedEntry;
        scopes_ = std::move(savedScopes);
        function_ = savedFunction;
        irInlineCache_[key] = result;
        return result;
    }

    IrVal irInlineCall(const IrFunction& body, const std::vector<int>& words, const NType& returnType) {
        irInlinedInstructions_ += irInstructionCount(body);
        const int vregBase = static_cast<int>(ir_.vregs.size()) - kFirstVreg;
        for (size_t v = kFirstVreg; v < body.vregs.size(); ++v) ir_.vregs.push_back(body.vregs[v]);
        auto mapV = [&](int v) { return v >= kFirstVreg ? v + vregBase : v; };
        const int objBase = static_cast<int>(ir_.objs.size());
        for (const IrFrameObj& o : body.objs) ir_.objs.push_back(o);
        const int blockBase = static_cast<int>(ir_.blocks.size());
        const int cont = blockBase + static_cast<int>(body.blocks.size());
        const int result = returnType.isVoid() ? -1 : irNewVreg();
        std::map<int, int> incomingWord;  // callee vreg receiving argument word k
        for (size_t k = 0; k < body.paramIncoming.size(); ++k) incomingWord[body.paramIncoming[k]] = static_cast<int>(k);
        irBr(blockBase);
        for (size_t n = 0; n < body.blocks.size(); ++n) {
            IrBlock nb;
            for (IrInst i : body.blocks[n].ins) {
                if (n == 0 && i.d >= kFirstVreg && incomingWord.count(i.d) &&
                    ((i.op == I_COPY && i.a < 4) || (i.op == I_LOAD && i.obj >= 0 && body.objs[i.obj].incoming))) {
                    const int w = incomingWord[i.d];
                    const int d = mapV(i.d);
                    i = IrInst{}; i.op = I_COPY; i.d = d; i.a = words[w];
                    nb.ins.push_back(i);
                    continue;
                }
                if (body.pollPointer >= 0 && i.d == body.pollPointer && irPollPointer_ >= 0) {
                    // share the caller's control-word pointer
                    int dd = mapV(i.d);
                    i = IrInst{}; i.op = I_COPY; i.d = dd; i.a = irPollPointer_;
                    nb.ins.push_back(i);
                    continue;
                }
                if (i.d >= 0) i.d = mapV(i.d);
                if (i.a >= 0) i.a = mapV(i.a);
                if (i.b >= 0) i.b = mapV(i.b);
                if (i.c >= 0) i.c = mapV(i.c);
                if (i.e >= 0) i.e = mapV(i.e);
                if (i.obj >= 0) i.obj += objBase;
                if (i.op == I_BR || i.op == I_CONDBR) { i.t1 += blockBase; if (i.t2 >= 0) i.t2 += blockBase; }
                if (i.op == I_SWITCH) { i.t2 += blockBase; for (int& t : i.table) t += blockBase; }
                if (i.op == I_RET) {
                    if (i.hasResult && result >= 0) {
                        for (size_t k = nb.ins.size(); k-- > 0;)
                            if (nb.ins[k].d == kPR0 && nb.ins[k].op != I_CALL) { nb.ins[k].d = result; break; }
                    }
                    i = IrInst{}; i.op = I_BR; i.t1 = cont;
                }
                nb.ins.push_back(i);
            }
            if (static_cast<int>(n) == body.entryPollBlock && !nb.ins.empty() && nb.ins.back().op == I_CONDBR) {
                IrInst br; br.op = I_BR; br.t1 = body.entryPollCont + blockBase;
                nb.ins.back() = br;
            }
            ir_.blocks.push_back(std::move(nb));
        }
        for (int c : body.coldBlocks) irCold_.insert(c + blockBase);
        const int legacyBase = static_cast<int>(ir_.legacy.size());
        for (IrLegacyCall call : body.legacy) {
            if (call.argsObj >= 0) call.argsObj += objBase;
            if (call.scratchObj >= 0) call.scratchObj += objBase;
            ir_.legacy.push_back(call);
        }
        for (int n = blockBase; n < cont; ++n)
            for (IrInst& x : ir_.blocks[n].ins) if (x.op == I_LEGACY) x.imm += legacyBase;
        if (body.hasCalls) ir_.hasCalls = true;
        if (body.usesFp) ir_.usesFp = true;
        ir_.outgoingBytes = std::max(ir_.outgoingBytes, body.outgoingBytes);
        for (const auto& h : body.helpers) ir_.helpers.insert(h);
        for (const auto& imp : body.imports) ir_.imports.insert(imp);
        irCur_ = irNewBlock();
        if (irCur_ != cont) irFail("inline block numbering");
        if (result < 0) return {-1, returnType};
        if (returnType.isFloat32()) return {irUn(I_TOF, result, true), returnType};
        return {result, returnType};
    }

    // ------------------------------------------------------------ statements
    // Cooperative safepoint: one load of the control word through a pointer
    // fetched once per function, then a branch to a cold yield block that
    // preserves every register.  A null yield_requested pointer is replaced by
    // the address of the (null, hence zero) context field itself.
    int irPollPointer_ = -1;
    std::set<int> irCold_;
    int irEntryPollBlock_ = -1;

    void irSetupPollPointer() {
        IrInst p; p.op = I_LOAD; p.d = irNewVreg(); p.a = kPR10; p.imm = 40; p.width = 4; irEmit(p);
        int alt = irBinImm(I_ADD, kPR10, 40);
        IrInst s; s.op = I_SELECT; s.d = irNewVreg(); s.a = p.d; s.imm = 0; s.cc = kCcEq; s.c = alt; s.e = p.d; irEmit(s);
        irPollPointer_ = s.d;
        ir_.pollPointer = s.d;
    }

    void irSafepoint() {
        if (preemptiveTarget) { apiMinor_ = std::max<uint16_t>(apiMinor_, 20); return; }
        IrInst w; w.op = I_LOAD; w.d = irNewVreg(); w.a = irPollPointer_; w.width = 4; w.vol = true; irEmit(w);
        int slow = irNewBlock(), cont = irNewBlock();
        irCold_.insert(slow);
        irCondBr(IrCompare{kCcNe, w.d, -1, 0, false}, slow, cont);
        irCur_ = slow;
        IrInst y; y.op = I_SAFEPOINT; irEmit(y);
        irBr(cont);
        irCur_ = cont;
        ir_.imports.insert({0, 1});
    }

    void irStatement(Stmt* s) {
        if (!s) return;
        switch (s->kind) {
            case StmtKind::Empty: return;
            case StmtKind::Block:
                pushScope();
                for (auto& child : s->statements) irStatement(child.get());
                popScope();
                return;
            case StmtKind::DeclarationList:
                for (auto& child : s->statements) irStatement(child.get());
                return;
            case StmtKind::Declaration: irDeclaration(s); return;
            case StmtKind::Expression: irExprDiscard(s->expr.get()); return;
            case StmtKind::If: {
                int t = irNewBlock(), f = irNewBlock(), join = s->other ? irNewBlock() : f;
                irCond(s->expr.get(), t, f);
                irCur_ = t; irStatement(s->body.get()); irBr(join);
                if (s->other) { irCur_ = f; irStatement(s->other.get()); irBr(join); }
                irCur_ = join;
                return;
            }
            case StmtKind::While: {
                int body = irNewBlock(), latch = irNewBlock(), exit = irNewBlock();
                irCond(s->expr.get(), body, exit);
                irBreak_.push_back(exit); irContinue_.push_back(latch);
                irCur_ = body; irSafepoint(); irStatement(s->body.get()); irBr(latch);
                irBreak_.pop_back(); irContinue_.pop_back();
                irCur_ = latch; irCond(s->expr.get(), body, exit);
                irCur_ = exit;
                return;
            }
            case StmtKind::DoWhile: {
                int body = irNewBlock(), latch = irNewBlock(), exit = irNewBlock();
                irStartBlock(body);
                irBreak_.push_back(exit); irContinue_.push_back(latch);
                irSafepoint(); irStatement(s->body.get()); irBr(latch);
                irBreak_.pop_back(); irContinue_.pop_back();
                irCur_ = latch; irCond(s->expr.get(), body, exit);
                irCur_ = exit;
                return;
            }
            case StmtKind::For: {
                pushScope();
                if (s->other) irStatement(s->other.get());
                else if (s->expr) irExprDiscard(s->expr.get());
                int body = irNewBlock(), step = irNewBlock(), exit = irNewBlock();
                if (s->expr2) irCond(s->expr2.get(), body, exit); else irBr(body);
                irBreak_.push_back(exit); irContinue_.push_back(step);
                irCur_ = body;
                if (!irBoundedFor(s)) irSafepoint();
                irStatement(s->body.get()); irBr(step);
                irBreak_.pop_back(); irContinue_.pop_back();
                irCur_ = step;
                if (s->expr3) irExprDiscard(s->expr3.get());
                if (s->expr2) irCond(s->expr2.get(), body, exit); else irBr(body);
                irCur_ = exit;
                popScope();
                return;
            }
            case StmtKind::Break:
                if (irBreak_.empty()) irFail("break outside loop");
                irBr(irBreak_.back());
                return;
            case StmtKind::Continue:
                if (irContinue_.empty()) irFail("continue outside loop");
                irBr(irContinue_.back());
                return;
            case StmtKind::Return: {
                IrInst r; r.op = I_RET;
                if (s->expr) {
                    if (function_->returnType.isVoid()) irFail("void return value");
                    IrVal v = irConvert(irExpr(s->expr.get()), function_->returnType);
                    int w = v.t.isFloat32() ? irUn(I_FROMF, v.v) : v.v;
                    irCopy(kPR0, w);
                    r.hasResult = true;
                } else if (!function_->returnType.isVoid()) {
                    irCopy(kPR0, irImm(0)); r.hasResult = true;
                }
                irEmit(r);
                return;
            }
            case StmtKind::Goto:
                irSafepoint();
                irBr(irLabel(s->name));
                return;
            case StmtKind::Label: {
                int block = irLabel(s->name);
                irStartBlock(block);
                irStatement(s->body.get());
                return;
            }
            case StmtKind::Switch: irSwitchStatement(s); return;
            case StmtKind::Case:
            case StmtKind::Default: {
                if (irSwitch_.empty()) irFail("case outside switch");
                auto found = irSwitch_.back().find(s);
                if (found == irSwitch_.back().end()) irFail("missing case label");
                irStartBlock(found->second);
                irStatement(s->body.get());
                return;
            }
        }
        irFail("statement");
    }

    // Short counted loops need no backedge poll: an enclosing loop or the
    // caller polls within a bounded number of iterations.
    static bool irMentionsWrite(const Expr* e, const std::string& name) {
        if (!e) return false;
        if ((e->kind == ExprKind::Assign || e->kind == ExprKind::IncDec) && e->lhs &&
            e->lhs->kind == ExprKind::Variable && e->lhs->text == name) return true;
        if (e->kind == ExprKind::Unary && e->text == "&") return true;
        if (irMentionsWrite(e->lhs.get(), name) || irMentionsWrite(e->rhs.get(), name) || irMentionsWrite(e->third.get(), name)) return true;
        for (const auto& a : e->args) if (irMentionsWrite(a.get(), name)) return true;
        return false;
    }
    static bool irUnsafeBody(const Stmt* s, const std::string& name) {
        if (!s) return false;
        if (s->kind == StmtKind::While || s->kind == StmtKind::DoWhile || s->kind == StmtKind::For ||
            s->kind == StmtKind::Goto || s->kind == StmtKind::Label) return true;
        if (s->kind == StmtKind::Declaration && s->name == name) return true;
        for (const Expr* e : {s->init.get(), s->expr.get(), s->expr2.get(), s->expr3.get()})
            if (irMentionsWrite(e, name)) return true;
        for (const auto& c : s->statements) if (irUnsafeBody(c.get(), name)) return true;
        return irUnsafeBody(s->body.get(), name) || irUnsafeBody(s->other.get(), name);
    }
    bool irBoundedFor(const Stmt* s) {
        if (!s->expr2 || !s->expr3) return false;
        std::string name;
        int64_t start = 0;
        auto constantOf = [](const Expr* e, int64_t& v) {
            if (!e || e->kind != ExprKind::Constant || e->type.isFloat() || e->type.isWide()) return false;
            v = static_cast<int32_t>(static_cast<uint32_t>(e->value));
            return true;
        };
        if (s->other && s->other->kind == StmtKind::Declaration && s->other->init) {
            name = s->other->name;
            if (!constantOf(s->other->init.get(), start)) return false;
        } else if (s->expr && s->expr->kind == ExprKind::Assign && (s->expr->text == "=" || s->expr->text.empty()) &&
                   s->expr->lhs->kind == ExprKind::Variable) {
            name = s->expr->lhs->text;
            if (!constantOf(s->expr->rhs.get(), start)) return false;
        } else return false;
        const Expr* c = s->expr2.get();
        int64_t limit;
        if (c->kind != ExprKind::Binary || !c->lhs || c->lhs->kind != ExprKind::Variable || c->lhs->text != name ||
            !constantOf(c->rhs.get(), limit)) return false;
        const Expr* st = s->expr3.get();
        int64_t step = 0;
        if (st->kind == ExprKind::IncDec && st->lhs->kind == ExprKind::Variable && st->lhs->text == name) step = st->text == "++" ? 1 : -1;
        else if (st->kind == ExprKind::Assign && st->lhs->kind == ExprKind::Variable && st->lhs->text == name &&
                 (st->text == "+=" || st->text == "-=") && constantOf(st->rhs.get(), step)) { if (st->text == "-=") step = -step; }
        else return false;
        if (step == 0) return false;
        int64_t trips;
        if ((c->text == "<" || c->text == "<=") && step > 0) trips = (limit - start + (c->text == "<=")) / step + 1;
        else if ((c->text == ">" || c->text == ">=") && step < 0) trips = (start - limit + (c->text == ">=")) / -step + 1;
        else return false;
        VariableLocation location;
        if (!tryLookupVariable(name, location) || location.global || location.type.isFloat() || location.type.isPointer() ||
            location.type.scalarBytes() != 4u || location.type.volatileValue) return false;
        if (trips > 256 || irUnsafeBody(s->body.get(), name)) return false;
        return true;
    }

    int irLabel(const std::string& name) {
        auto found = irLabels_.find(name);
        if (found != irLabels_.end()) return found->second;
        int block = irNewBlock();
        irLabels_[name] = block;
        return block;
    }

    void irSwitchStatement(Stmt* s) {
        IrVal selector = irExpr(s->expr.get());
        if (selector.t.isPointer() || selector.t.isFloat() || selector.t.isArray() || selector.t.isWide())
            irFail("switch selector");
        std::vector<Stmt*> cases;
        Stmt* defaultCase = nullptr;
        collectSwitchLabels(s->body.get(), cases, defaultCase, false);
        std::unordered_map<const Stmt*, int> labels;
        for (Stmt* c : cases) labels[c] = irNewBlock();
        int exit = irNewBlock();
        if (defaultCase) labels[defaultCase] = irNewBlock();
        int fallback = defaultCase ? labels[defaultCase] : exit;
        // Sorted cases, dispatched by binary search over compare chains.
        std::vector<std::pair<uint32_t, int>> sorted;
        for (Stmt* c : cases) sorted.push_back({static_cast<uint32_t>(c->caseValue), labels[c]});
        const bool isUnsigned = narmPromote(selector.t).isUnsigned();
        std::sort(sorted.begin(), sorted.end(), [&](const auto& x, const auto& y) {
            return isUnsigned ? x.first < y.first : static_cast<int32_t>(x.first) < static_cast<int32_t>(y.first);
        });
        std::function<void(size_t, size_t)> dispatch = [&](size_t lo, size_t hi) {
            if (hi - lo <= 4u) {
                for (size_t i = lo; i < hi; ++i) {
                    int next = irNewBlock();
                    irCondBr(IrCompare{kCcEq, selector.v, -1, sorted[i].first, false}, sorted[i].second, next);
                    irCur_ = next;
                }
                irBr(fallback);
                return;
            }
            size_t mid = (lo + hi) / 2u;
            int upper = irNewBlock(), lower = irNewBlock();
            irCondBr(IrCompare{isUnsigned ? kCcHs : kCcGe, selector.v, -1, sorted[mid].first, false}, upper, lower);
            irCur_ = lower; dispatch(lo, mid);
            irCur_ = upper; dispatch(mid, hi);
        };
        // dense case values use a TBB/TBH jump table
        bool table = false;
        if (sorted.size() >= 5u) {
            const int64_t lo = isUnsigned ? static_cast<int64_t>(sorted.front().first) : static_cast<int32_t>(sorted.front().first);
            const int64_t hi = isUnsigned ? static_cast<int64_t>(sorted.back().first) : static_cast<int32_t>(sorted.back().first);
            const int64_t range = hi - lo + 1;
            if (range <= 1024 && range <= static_cast<int64_t>(sorted.size()) * 3 + 8) {
                int index = lo ? irBinImm(I_SUB, selector.v, static_cast<uint32_t>(lo)) : selector.v;
                IrInst sw; sw.op = I_SWITCH; sw.a = index; sw.imm = range; sw.t2 = fallback;
                sw.table.assign(static_cast<size_t>(range), fallback);
                for (const auto& c : sorted) {
                    const int64_t v = isUnsigned ? static_cast<int64_t>(c.first) : static_cast<int32_t>(c.first);
                    sw.table[static_cast<size_t>(v - lo)] = c.second;
                }
                irEmit(sw);
                table = true;
            }
        }
        if (!table) dispatch(0, sorted.size());
        irSwitch_.push_back(std::move(labels));
        irBreak_.push_back(exit);
        irCur_ = irNewBlock();  // unreachable until the first case label
        irStatement(s->body.get());
        irBr(exit);
        irBreak_.pop_back();
        irSwitch_.pop_back();
        irCur_ = exit;
    }

    void irDeclaration(Stmt* s) {
        if (s->staticStorage) {
            Global* global = findGlobal(s->staticSymbol);
            if (!global) irFail("static local storage");
            VariableLocation location = globalLocation(*global);
            location.type = s->declType;
            declareLocal(s->name, location, s->where);
            return;
        }
        if (s->declType.isWide()) irFail("wide local");
        irDeclare(s->name, s->declType, s->frameOffset, s->where);
        VariableLocation location{s->declType, false, s->frameOffset};
        const NType& type = s->declType;
        if (!s->aggregateInitializers.empty() || (s->hasAggregateInit && irAggregate(type))) {
            int obj = irLocalObj_.at(s->frameOffset);
            irZeroObject(obj, type.objectBytes());
            for (AggregateInitializer& init : s->aggregateInitializers) {
                if (init.type.isWide()) irFail("wide initializer");
                IrVal v = irConvert(irExpr(init.value.get()), init.type);
                IrLv lv; lv.base = kPSP; lv.obj = obj; lv.off = init.offset; lv.type = init.type;
                irStore(lv, v.v);
            }
            return;
        }
        if (type.isArray()) {
            if (!s->hasAggregateInit) return;
            int obj = irLocalObj_.at(s->frameOffset);
            if (!s->initSymbols.empty()) {
                for (size_t i = 0; i < s->initSymbols.size(); ++i) {
                    int v;
                    if (s->initSymbols[i].empty()) v = irImm(0);
                    else {
                        Function* target = findFunction(s->initSymbols[i]);
                        if (!target || !target->defined) irFail("function initializer");
                        v = irFunctionAddress(*target).v;
                    }
                    IrLv lv; lv.base = kPSP; lv.obj = obj; lv.off = static_cast<int64_t>(i) * 4; lv.type = NType{BaseType::U32, 0};
                    irStore(lv, v);
                }
                return;
            }
            NType element = type;
            while (element.isArray()) element = element.elementType();
            if (element.isWide() || irAggregate(element)) irFail("array initializer element");
            const uint32_t bytes = element.objectBytes();
            for (size_t i = 0; i < s->initValues.size(); ++i) {
                IrLv lv; lv.base = kPSP; lv.obj = obj; lv.off = static_cast<int64_t>(i) * bytes; lv.type = element;
                int v;
                if (element.isFloat32()) {
                    IrInst f; f.op = I_FIMM; f.d = irNewVreg(true); f.imm = static_cast<uint32_t>(s->initValues[i]); irEmit(f); v = f.d;
                } else v = irImm(static_cast<uint32_t>(s->initValues[i]));
                irStore(lv, v);
            }
            return;
        }
        if (!s->init) return;
        IrVal v = irConvert(irExpr(s->init.get()), type);
        irStoreLocal(s->frameOffset, type, v.v);
    }

    void irStoreLocal(uint32_t frameOffset, const NType& type, int value) {
        auto reg = irLocalReg_.find(frameOffset);
        if (reg != irLocalReg_.end()) { irCopy(reg->second, value); return; }
        IrLv lv; lv.base = kPSP; lv.obj = irLocalObj_.at(frameOffset); lv.type = type; lv.vol = type.volatileValue;
        irStore(lv, value);
    }

    void irZeroObject(int obj, uint32_t bytes) {
        int zero = irImm(0);
        uint32_t offset = 0;
        for (; offset + 4u <= bytes; offset += 4u) {
            IrInst s; s.op = I_STORE; s.a = kPSP; s.obj = obj; s.imm = offset; s.c = zero; s.width = 4; irEmit(s);
        }
        for (; offset < bytes; ++offset) {
            IrInst s; s.op = I_STORE; s.a = kPSP; s.obj = obj; s.imm = offset; s.c = zero; s.width = 1; irEmit(s);
        }
    }

    // ------------------------------------------------------------ function
    void irLowerFunction(Function& function) {
        ir_ = IrFunction{};
        ir_.vregs.resize(kFirstVreg);
        for (int i = kPS0; i < kFirstVreg; ++i) ir_.vregs[i].fp = true;
        irLocalReg_.clear(); irLocalObj_.clear(); irBreak_.clear(); irContinue_.clear(); irSwitch_.clear();
        irLabels_.clear(); irExposed_.clear(); irPreheaders_.clear(); irCold_.clear();
        irCollectExposed(function.body.get());
        if (function.returnType.isWide() || irAggregate(function.returnType)) irFail("wide return type");
        irCur_ = irNewBlock();
        pushScope();
        unsigned word = 0;
        for (const Parameter& param : function.params) {
            if (param.type.isWide() || irAggregate(param.type)) irFail("wide parameter");
            irDeclare(param.name, param.type, param.frameOffset, param.where);
            int incoming;
            if (word < 4u) {
                incoming = irNewVreg();
                irCopy(incoming, kPR0 + static_cast<int>(word));
            } else {
                IrFrameObj o; o.incoming = true; o.incomingWord = word - 4u;
                ir_.objs.push_back(o);
                IrInst l; l.op = I_LOAD; l.d = irNewVreg(); l.a = kPSP; l.obj = static_cast<int>(ir_.objs.size()) - 1; l.width = 4;
                irEmit(l);
                incoming = l.d;
            }
            ++word;
            ir_.paramIncoming.push_back(incoming);
            // AAPCS does not require callers to extend narrow arguments.
            IrVal v{incoming, param.type.isFloat32() ? NType{BaseType::F32, 0} : NType{BaseType::U32, 0}};
            if (param.type.isFloat32()) v.v = irUn(I_TOF, incoming, true);
            else if (!param.type.isPointer() && param.type.scalarBytes() < 4u) {
                IrOpc op = param.type.scalarBytes() == 1u ? (param.type.base == BaseType::I8 ? I_SXTB : I_UXTB)
                                                          : (param.type.base == BaseType::I16 ? I_SXTH : I_UXTH);
                v.v = irUn(op, incoming);
            }
            irStoreLocal(param.frameOffset, param.type, v.v);
        }
        irSetupPollPointer();
        // entry poll: ldr t,[sl,#40]; cbz t,cont; ldr w,[t]; cbnz w,slow
        irEntryPollBlock_ = irCur_;
        int afterEntryPoll = irCur_;
        if (preemptiveTarget) apiMinor_ = std::max<uint16_t>(apiMinor_, 20);
        else {
            IrInst p; p.op = I_LOAD; p.d = irNewVreg(); p.a = kPR10; p.imm = 40; p.width = 4; irEmit(p);
            int check = irNewBlock(), cont = irNewBlock(), slow = irNewBlock();
            irCold_.insert(slow);
            irCondBr(IrCompare{kCcEq, p.d, -1, 0, false}, cont, check);
            irCur_ = check;
            IrInst w; w.op = I_LOAD; w.d = irNewVreg(); w.a = p.d; w.width = 4; w.vol = true; irEmit(w);
            irCondBr(IrCompare{kCcNe, w.d, -1, 0, false}, slow, cont);
            irCur_ = slow;
            IrInst y; y.op = I_SAFEPOINT; irEmit(y);
            irBr(cont);
            irCur_ = cont;
            afterEntryPoll = cont;
            ir_.imports.insert({0, 1});
            ir_.entryPollBlock = irEntryPollBlock_;
            ir_.entryPollCont = cont;
        }
        irStatement(function.body.get());
        if (!irTerminated()) {
            IrInst r; r.op = I_RET;
            if (!function.returnType.isVoid()) { irCopy(kPR0, irImm(0)); r.hasResult = true; }
            irEmit(r);
        }
        popScope();
        ir_.coldBlocks.assign(irCold_.begin(), irCold_.end());
        // Leaf functions are bounded unless they loop; loops poll at backedges.
        if (!ir_.hasCalls && !preemptiveTarget) {
            auto& ins = ir_.blocks[irEntryPollBlock_].ins;
            IrInst br; br.op = I_BR; br.t1 = afterEntryPoll;
            ins.back() = br;
        }
    }
