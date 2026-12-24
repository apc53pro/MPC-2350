    // =====================================================================
    // Thumb-2 selection, frame layout and branch relaxation for IR functions
    // =====================================================================
    struct IrAsmItem {
        uint8_t kind = 0;       // 0 raw, 1 branch, 2 call, 3 label, 4 cbz/cbnz, 5 tbb/tbh + table
        std::vector<int> table; // kind 5 targets
        bool halfwords = false; // kind 5: TBH
        std::vector<uint16_t> hw;
        int target = -1;
        uint8_t cc = kCcAl;
        int reg = 0;
        bool nonzero = false;
        std::string sym;
        int size = 0;
        uint32_t at = 0;
        uint32_t order = 0;     // index in irAsm_ (kind 5: which targets lie before the table)
    };
    std::vector<IrAsmItem> irAsm_;
    std::unordered_map<int, uint32_t> irLabelOrder_;  // label -> index of its item in irAsm_
    int irNextLabel_ = 0;
    uint32_t irLocalsBytes_ = 0, irPushBytes_ = 0;
    std::vector<int> irPushList_;
    unsigned irVpushCount_ = 0;
    bool irPushLr_ = false;
    std::vector<std::pair<int, int>> irSlowStubs_;  // (slow label, return label)

    void irRaw(uint16_t h) {
        if (irAsm_.empty() || irAsm_.back().kind != 0) irAsm_.emplace_back();
        irAsm_.back().hw.push_back(h);
    }
    void irRaw32(uint16_t a, uint16_t b) { irRaw(a); irRaw(b); }
    int irFlagsReg_ = -1;      // register whose N/Z the flags currently describe
    bool irWantFlags_ = false; // the next instruction tests this result against zero
    void irLabelHere(int label) { IrAsmItem it; it.kind = 3; it.target = label; irAsm_.push_back(it); irFlagsReg_ = -1; }
    void irBranch(int label, uint8_t cc = kCcAl) { IrAsmItem it; it.kind = 1; it.target = label; it.cc = cc; it.size = 2; irAsm_.push_back(it); }
    void irCbz(int reg, int label, bool nonzero) {
        IrAsmItem it; it.kind = 4; it.target = label; it.reg = reg; it.nonzero = nonzero; it.size = 2; irAsm_.push_back(it);
    }
    int irNewAsmLabel() { return irNextLabel_++; }

    int irR(int v) const {
        if (v < 0) throw IrUnsupported{"missing operand"};
        if (v < kFirstVreg) return v < kPS0 ? v : v - kPS0;
        int c = irColor_[v];
        if (c < 0) throw IrUnsupported{"uncolored vreg"};
        return c < kPS0 ? c : c - kPS0;
    }
    static bool irLow(int r) { return r < 8; }

    // ---- encoders
    void irMovImm(int d, uint32_t k) {
        uint32_t enc;
        if (irLow(d) && k <= 255u) { irRaw(static_cast<uint16_t>(0x2000u | (d << 8) | k)); return; }
        if (irModifiedEncode(k, enc)) { irDpImm(2, false, 15, d, enc); return; }
        if (irModifiedEncode(~k, enc)) { irDpImm(3, false, 15, d, enc); return; }
        irMovw(d, static_cast<uint16_t>(k));
        if (k >> 16) irMovt(d, static_cast<uint16_t>(k >> 16));
    }
    void irMovw(int d, uint16_t imm) {
        irRaw32(static_cast<uint16_t>(0xF240u | (((imm >> 11) & 1u) << 10) | ((imm >> 12) & 0xFu)),
                static_cast<uint16_t>((((imm >> 8) & 7u) << 12) | (d << 8) | (imm & 0xFFu)));
    }
    void irMovt(int d, uint16_t imm) {
        irRaw32(static_cast<uint16_t>(0xF2C0u | (((imm >> 11) & 1u) << 10) | ((imm >> 12) & 0xFu)),
                static_cast<uint16_t>((((imm >> 8) & 7u) << 12) | (d << 8) | (imm & 0xFFu)));
    }
    // data processing, modified immediate: op AND0 BIC1 ORR2 ORN3 EOR4 ADD8 SUB13 RSB14
    void irDpImm(unsigned op, bool s, int n, int d, uint32_t enc) {
        if (irWantFlags_ && d != 15 && op != 2 && op != 3) s = true;
        if (s && d != 15) irFlagsReg_ = d;
        irRaw32(static_cast<uint16_t>(0xF000u | (((enc >> 11) & 1u) << 10) | (op << 5) | (s ? 0x10u : 0u) | n),
                static_cast<uint16_t>((((enc >> 8) & 7u) << 12) | (d << 8) | (enc & 0xFFu)));
    }
    void irDpReg(unsigned op, bool s, int n, int d, int m, unsigned type = 0, unsigned amount = 0) {
        if (irWantFlags_ && d != 15 && n != 15) s = true;
        if (s && d != 15) irFlagsReg_ = d;
        irRaw32(static_cast<uint16_t>(0xEA00u | (op << 5) | (s ? 0x10u : 0u) | n),
                static_cast<uint16_t>(((amount >> 2) << 12) | (d << 8) | ((amount & 3u) << 6) | (type << 4) | m));
    }
    void irMovReg(int d, int a) {
        if (d == a) return;
        irRaw(static_cast<uint16_t>(0x4600u | ((d & 8) << 4) | (a << 3) | (d & 7)));
    }
    void irAddImm(int d, int a, uint32_t k, bool subtract) {
        uint32_t enc;
        if (k == 0u) { irMovReg(d, a); return; }
        if (a == kPSP && d == kPSP && !(k & 3u) && k <= 508u) { irRaw(static_cast<uint16_t>((subtract ? 0xB080u : 0xB000u) | (k >> 2))); return; }
        if (!subtract && a == kPSP && irLow(d) && !(k & 3u) && k <= 1020u) { irRaw(static_cast<uint16_t>(0xA800u | (d << 8) | (k >> 2))); return; }
        if (irLow(d) && irLow(a) && k <= 7u) { irRaw(static_cast<uint16_t>((subtract ? 0x1E00u : 0x1C00u) | (k << 6) | (a << 3) | d)); irFlagsReg_ = d; return; }
        if (irLow(d) && d == a && k <= 255u) { irRaw(static_cast<uint16_t>((subtract ? 0x3800u : 0x3000u) | (d << 8) | k)); irFlagsReg_ = d; return; }
        if (irModifiedEncode(k, enc)) { irDpImm(subtract ? 13u : 8u, false, a, d, enc); return; }
        if (k <= 4095u) {
            irRaw32(static_cast<uint16_t>((subtract ? 0xF2A0u : 0xF200u) | (((k >> 11) & 1u) << 10) | a),
                    static_cast<uint16_t>((((k >> 8) & 7u) << 12) | (d << 8) | (k & 0xFFu)));
            return;
        }
        if (d != a && d != kPSP) {  // d is free scratch
            irMovImm(d, k);
            if (subtract) irDpReg(13, false, a, d, d);
            else irRaw(static_cast<uint16_t>(0x4400u | ((d & 8) << 4) | (a << 3) | (d & 7)));
            return;
        }
        throw IrUnsupported{"unencodable immediate"};
    }
    void irAdjustSp(uint32_t bytes, bool subtract) {
        while (bytes) {
            uint32_t chunk = std::min<uint32_t>(bytes, bytes <= 508u ? 508u : 4092u);
            if (chunk > 508u) chunk &= ~3u;
            irAddImm(kPSP, kPSP, chunk, subtract);
            bytes -= chunk;
        }
    }
    void irCompareCore(int a, int b, int64_t imm) {
        if (b < 0) {
            uint32_t k = static_cast<uint32_t>(imm), enc;
            if (irLow(a) && k <= 255u) { irRaw(static_cast<uint16_t>(0x2800u | (a << 8) | k)); return; }
            if (irModifiedEncode(k, enc)) { irDpImm(13, true, a, 15, enc); return; }
            if (irModifiedEncode(0u - k, enc)) { irDpImm(8, true, a, 15, enc); return; }
            throw IrUnsupported{"compare immediate"};
        }
        int rb = b;
        if (irLow(a) && irLow(rb)) irRaw(static_cast<uint16_t>(0x4280u | (rb << 3) | a));
        else irRaw(static_cast<uint16_t>(0x4500u | ((a & 8) << 4) | (rb << 3) | (a & 7)));
    }
    void irVfp3(uint16_t first, uint16_t second, int d, int n, int m) {
        irRaw32(static_cast<uint16_t>(first | ((d & 1) << 6) | (n >> 1)),
                static_cast<uint16_t>(second | ((d >> 1) << 12) | ((n & 1) << 7) | ((m & 1) << 5) | (m >> 1)));
    }
    void irVfp2(uint16_t first, uint16_t second, int d, int m) {
        irRaw32(static_cast<uint16_t>(first | ((d & 1) << 6)),
                static_cast<uint16_t>(second | ((d >> 1) << 12) | ((m & 1) << 5) | (m >> 1)));
    }
    void irCompare(const IrInst& i) {
        if (i.tst) {
            int a = irR(i.a);
            if (i.b < 0) {
                uint32_t enc;
                if (!irModifiedEncode(static_cast<uint32_t>(i.imm), enc)) throw IrUnsupported{"tst immediate"};
                irDpImm(0, true, a, 15, enc);
            } else {
                int b = irR(i.b);
                if (!i.shAmt && irLow(a) && irLow(b)) irRaw(static_cast<uint16_t>(0x4200u | (b << 3) | a));
                else irDpReg(0, true, a, 15, b, i.shType, i.shAmt);
            }
            return;
        }
        if (i.fcmp) {
            int a = irR(i.a);
            if (i.b < 0) irRaw32(static_cast<uint16_t>(0xEEB5u | ((a & 1) << 6)), static_cast<uint16_t>(0x0A40u | ((a >> 1) << 12)));
            else irVfp2(0xEEB4u, 0x0A40u, a, irR(i.b));
            irRaw32(0xEEF1u, 0xFA10u);
            return;
        }
        irCompareCore(irR(i.a), i.b < 0 ? -1 : irR(i.b), i.imm);
    }
    void irIt(uint8_t cc, int count, bool elseSecond) {
        uint16_t mask = count == 1 ? 0x8u : static_cast<uint16_t>(((elseSecond ? (~cc & 1u) : (cc & 1u)) << 3) | 0x4u);
        irRaw(static_cast<uint16_t>(0xBF00u | (cc << 4) | mask));
    }
    void irMovImmInIt(int d, uint32_t k) {  // k in 0..255, no flag change inside IT
        if (irLow(d)) irRaw(static_cast<uint16_t>(0x2000u | (d << 8) | k));
        else irDpImm(2, false, 15, d, k);
    }

    // memory: kinds 0 ldr,1 str; width 1/2/4; sign
    void irMemory(bool store, int width, bool sign, int t, int n, int m, unsigned shift, int64_t off) {
        if (m >= 0) {
            if (!shift && irLow(t) && irLow(n) && irLow(m)) {
                uint16_t op;
                if (store) op = width == 4 ? 0x5000u : width == 2 ? 0x5200u : 0x5400u;
                else op = width == 4 ? 0x5800u : width == 2 ? (sign ? 0x5E00u : 0x5A00u) : (sign ? 0x5600u : 0x5C00u);
                irRaw(static_cast<uint16_t>(op | (m << 6) | (n << 3) | t));
                return;
            }
            uint16_t op;
            if (store) op = width == 4 ? 0xF840u : width == 2 ? 0xF820u : 0xF800u;
            else op = width == 4 ? 0xF850u : width == 2 ? (sign ? 0xF930u : 0xF830u) : (sign ? 0xF910u : 0xF810u);
            irRaw32(static_cast<uint16_t>(op | n), static_cast<uint16_t>((t << 12) | (shift << 4) | m));
            return;
        }
        if (off >= 0) {
            const uint32_t k = static_cast<uint32_t>(off);
            if (width == 4 && n == kPSP && irLow(t) && !(k & 3u) && k <= 1020u) {
                irRaw(static_cast<uint16_t>((store ? 0x9000u : 0x9800u) | (t << 8) | (k >> 2)));
                return;
            }
            if (irLow(t) && irLow(n) && !(width == 1 && sign) && !(width == 2 && sign)) {
                if (width == 4 && !(k & 3u) && k <= 124u) { irRaw(static_cast<uint16_t>((store ? 0x6000u : 0x6800u) | ((k >> 2) << 6) | (n << 3) | t)); return; }
                if (width == 2 && !(k & 1u) && k <= 62u) { irRaw(static_cast<uint16_t>((store ? 0x8000u : 0x8800u) | ((k >> 1) << 6) | (n << 3) | t)); return; }
                if (width == 1 && k <= 31u) { irRaw(static_cast<uint16_t>((store ? 0x7000u : 0x7800u) | (k << 6) | (n << 3) | t)); return; }
            }
            if (k <= 4095u) {
                uint16_t op;
                if (store) op = width == 4 ? 0xF8C0u : width == 2 ? 0xF8A0u : 0xF880u;
                else op = width == 4 ? 0xF8D0u : width == 2 ? (sign ? 0xF9B0u : 0xF8B0u) : (sign ? 0xF990u : 0xF890u);
                irRaw32(static_cast<uint16_t>(op | n), static_cast<uint16_t>((t << 12) | k));
                return;
            }
            throw IrUnsupported{"memory offset"};
        }
        if (off < -255) throw IrUnsupported{"negative memory offset"};
        uint16_t op;
        if (store) op = width == 4 ? 0xF840u : width == 2 ? 0xF820u : 0xF800u;
        else op = width == 4 ? 0xF850u : width == 2 ? (sign ? 0xF930u : 0xF830u) : (sign ? 0xF910u : 0xF810u);
        irRaw32(static_cast<uint16_t>(op | n), static_cast<uint16_t>((t << 12) | 0x0C00u | static_cast<uint32_t>(-off)));
    }
    void irFloatMemory(bool store, int s, int n, int64_t off) {
        if ((off & 3) || off < -1020 || off > 1020) throw IrUnsupported{"vldr offset"};
        const bool up = off >= 0;
        const uint32_t k = static_cast<uint32_t>(up ? off : -off) >> 2;
        uint16_t first = static_cast<uint16_t>((store ? 0xED00u : 0xED10u) | (up ? 0x80u : 0u) | ((s & 1) << 6) | n);
        irRaw32(first, static_cast<uint16_t>(((s >> 1) << 12) | 0x0A00u | k));
    }

    int64_t irObjOffset(int obj) const {
        const IrFrameObj& o = ir_.objs[obj];
        if (o.incoming)
            return static_cast<int64_t>(irLocalsBytes_ + irVpushCount_ * 4u + irPushBytes_ + o.incomingWord * 4u);
        return o.offset;
    }

    void irEmitPrologue() {
        if (!irPushList_.empty()) {
            bool high = false; uint16_t list = 0;
            for (int r : irPushList_) { list |= static_cast<uint16_t>(1u << r); if (r >= 8 && r != 14) high = true; }
            if (!high) irRaw(static_cast<uint16_t>(0xB400u | ((list >> 14) & 1u) << 8 | (list & 0xFFu)));
            else irRaw32(0xE92Du, list);
        }
        if (irVpushCount_) irRaw32(0xED2Du, static_cast<uint16_t>(0x8A00u | irVpushCount_));
        irAdjustSp(irLocalsBytes_, true);
    }
    void irEmitEpilogue() {
        irAdjustSp(irLocalsBytes_, false);
        if (irVpushCount_) irRaw32(0xECBDu, static_cast<uint16_t>(0x8A00u | irVpushCount_));
        if (irPushList_.empty()) { irRaw(0x4770u); return; }
        bool high = false; uint16_t list = 0;
        for (int r : irPushList_) { int rr = r == 14 ? 15 : r; list |= static_cast<uint16_t>(1u << rr); if (r >= 8 && r != 14) high = true; }
        if (!high) irRaw(static_cast<uint16_t>(0xBC00u | ((list >> 15) & 1u) << 8 | (list & 0xFFu)));
        else irRaw32(0xE8BDu, list);
    }

    void irComputeFrame() {
        IrFunction& fn = ir_;
        std::set<int> usedCore; int maxFp = -1;
        for (auto& b : fn.blocks) {
            if (!b.reachable) continue;
            for (auto& i : b.ins) {
                irForDefs(i, [&](int v) {
                    if (i.op == I_CALL) return;
                    int c = v < kFirstVreg ? v : irColor_[v];
                    if (c < 0) return;
                    if (c < kPS0) usedCore.insert(c); else maxFp = std::max(maxFp, c - kPS0);
                });
            }
        }
        irPushList_.clear();
        for (int r : {4, 5, 6, 7, 11}) if (usedCore.count(r)) irPushList_.push_back(r);
        irPushLr_ = fn.hasCalls || usedCore.count(14) || !irPushList_.empty();
        if (irPushLr_) irPushList_.push_back(14);
        irVpushCount_ = maxFp >= 16 ? static_cast<unsigned>(maxFp - 15) : 0u;
        irPushBytes_ = static_cast<uint32_t>(irPushList_.size()) * 4u;
        uint32_t locals = irObjectAreaBytes_ + irSpillBytes_;
        locals = alignUp(locals, 4u);
        if (!locals && !irVpushCount_ && (irPushBytes_ % 8u) && !usedCore.count(3) && !irPushList_.empty()) {
            irPushList_.insert(irPushList_.begin(), 3);  // pad with a dead caller-saved register
            irPushBytes_ += 4u;
        }
        while ((locals + irPushBytes_ + irVpushCount_ * 4u) % 8u) locals += 4u;
        irLocalsBytes_ = locals;
        if (irLocalsBytes_ > 16u * 1024u + 4096u) throw IrUnsupported{"frame too large"};
    }

    void irEmitYield() {
        irRaw32(0xE92Du, 0x500Fu);                       // push {r0-r3, r12, lr}
        if (ir_.usesFp) irRaw32(0xED2Du, 0x0A10u);       // vpush {s0-s15}
        irRaw(0x4650u);                                  // mov r0, sl
        irRaw(0x2100u);                                  // movs r1, #0
        irRaw32(0xF8DAu, 0x2008u);                       // ldr.w r2, [sl, #8]
        irRaw(0x6952u);                                  // ldr r2, [r2, #20]
        irRaw(0x4790u);                                  // blx r2  (NativeApi.yield)
        if (ir_.usesFp) irRaw32(0xECBDu, 0x0A10u);       // vpop {s0-s15}
        irRaw32(0xE8BDu, 0x500Fu);                       // pop {r0-r3, r12, lr}
    }

    void irSelectInstruction(const IrInst& i, int nextBlock) {
        auto R = [&](int v) { return irR(v); };
        const int flags = irFlagsReg_;
        irFlagsReg_ = -1;
        auto flagsFor = [&](const IrInst& c) {
            return !c.tst && !c.fcmp && c.b < 0 && c.imm == 0 && (c.cc == kCcEq || c.cc == kCcNe) && flags >= 0 && flags == R(c.a);
        };
        switch (i.op) {
            case I_NOP: return;
            case I_IMM: irMovImm(R(i.d), static_cast<uint32_t>(i.imm)); return;
            case I_COPY: {
                int d = R(i.d), a = R(i.a);
                if (d == a) return;
                if (irIsFp(i.d)) irVfp2(0xEEB0u, 0x0A40u, d, a);
                else irMovReg(d, a);
                return;
            }
            case I_FRAMEADDR: {
                int d = R(i.d);
                int64_t off = irObjOffset(i.obj) + i.imm;
                if (off < 0) throw IrUnsupported{"negative frame address"};
                if (off == 0) { irMovReg(d, kPSP); return; }
                uint32_t k = static_cast<uint32_t>(off);
                if (irLow(d) && !(k & 3u) && k <= 1020u) { irRaw(static_cast<uint16_t>(0xA800u | (d << 8) | (k >> 2))); return; }
                if (k <= 4095u) {
                    irRaw32(static_cast<uint16_t>(0xF20Du | (((k >> 11) & 1u) << 10)), static_cast<uint16_t>((((k >> 8) & 7u) << 12) | (d << 8) | (k & 0xFFu)));
                    return;
                }
                irMovImm(d, k);
                irRaw(static_cast<uint16_t>(0x4468u | ((d & 8) << 4) | (d & 7)));  // add d, sp, d
                return;
            }
            case I_ADD: case I_SUB: {
                const bool sub = i.op == I_SUB;
                int d = R(i.d), a = R(i.a);
                if (i.b < 0) {
                    int64_t k = static_cast<int32_t>(static_cast<uint32_t>(i.imm));
                    uint32_t uk = static_cast<uint32_t>(i.imm);
                    uint32_t enc;
                    if (uk <= 4095u || irModifiedEncode(uk, enc) || a == kPSP) irAddImm(d, a, uk, sub);
                    else irAddImm(d, a, static_cast<uint32_t>(-k), !sub);
                    return;
                }
                int b = R(i.b);
                if (!i.shAmt && irLow(d) && irLow(a) && irLow(b)) { irRaw(static_cast<uint16_t>((sub ? 0x1A00u : 0x1800u) | (b << 6) | (a << 3) | d)); irFlagsReg_ = d; return; }
                if (!i.shAmt && !sub && d == a && a != kPSP && b != kPSP) { irRaw(static_cast<uint16_t>(0x4400u | ((d & 8) << 4) | (b << 3) | (d & 7))); return; }
                if (!i.shAmt && !sub && d == b && a != kPSP && b != kPSP) { irRaw(static_cast<uint16_t>(0x4400u | ((d & 8) << 4) | (a << 3) | (d & 7))); return; }
                irDpReg(sub ? 13u : 8u, false, a, d, b, i.shType, i.shAmt);
                return;
            }
            case I_RSB: {
                int d = R(i.d), a = R(i.a);
                if (i.b < 0) {
                    uint32_t enc;
                    if (i.imm == 0 && irLow(d) && irLow(a)) { irRaw(static_cast<uint16_t>(0x4240u | (a << 3) | d)); return; }
                    if (!irModifiedEncode(static_cast<uint32_t>(i.imm), enc)) throw IrUnsupported{"rsb immediate"};
                    irDpImm(14, false, a, d, enc);
                    return;
                }
                irDpReg(14, false, a, d, R(i.b), i.shType, i.shAmt);
                return;
            }
            case I_AND: case I_ORR: case I_EOR: case I_BIC: {
                int d = R(i.d), a = R(i.a);
                const unsigned op = i.op == I_AND ? 0u : i.op == I_BIC ? 1u : i.op == I_ORR ? 2u : 4u;
                if (i.b < 0) {
                    uint32_t k = static_cast<uint32_t>(i.imm), enc;
                    if (i.op == I_AND && k == 0xffu) { irExtend(I_UXTB, d, a); return; }
                    if (i.op == I_AND && k == 0xffffu) { irExtend(I_UXTH, d, a); return; }
                    if (irModifiedEncode(k, enc)) { irDpImm(op, false, a, d, enc); return; }
                    if (i.op == I_AND && irModifiedEncode(~k, enc)) { irDpImm(1, false, a, d, enc); return; }
                    if (i.op == I_ORR && irModifiedEncode(~k, enc)) { irDpImm(3, false, a, d, enc); return; }
                    if (i.op == I_BIC && irModifiedEncode(~k, enc)) { irDpImm(0, false, a, d, enc); return; }
                    if (i.op == I_AND && k && !(k & (k + 1u))) {
                        unsigned w = 0; for (uint32_t m = k; m; m >>= 1) ++w;
                        irBitfield(false, d, a, 0, w); return;
                    }
                    throw IrUnsupported{"logical immediate"};
                }
                int b = R(i.b);
                const uint16_t narrow = i.op == I_AND ? 0x4000u : i.op == I_ORR ? 0x4300u : i.op == I_EOR ? 0x4040u : 0x4380u;
                if (!i.shAmt && irLow(d) && irLow(b) && d == a) { irRaw(static_cast<uint16_t>(narrow | (b << 3) | d)); irFlagsReg_ = d; return; }
                if (!i.shAmt && irLow(d) && irLow(a) && d == b && i.op != I_BIC) { irRaw(static_cast<uint16_t>(narrow | (a << 3) | d)); irFlagsReg_ = d; return; }
                irDpReg(op, false, a, d, b, i.shType, i.shAmt);
                return;
            }
            case I_LSL: case I_LSR: case I_ASR: {
                int d = R(i.d), a = R(i.a);
                const unsigned type = i.op == I_LSL ? 0u : i.op == I_LSR ? 1u : 2u;
                if (i.b < 0) {
                    uint32_t k = static_cast<uint32_t>(i.imm);
                    if (k == 0u) { irMovReg(d, a); return; }
                    if (k > 31u) throw IrUnsupported{"shift amount"};
                    if (irLow(d) && irLow(a)) { irRaw(static_cast<uint16_t>((type == 0 ? 0x0000u : type == 1 ? 0x0800u : 0x1000u) | (k << 6) | (a << 3) | d)); irFlagsReg_ = d; return; }
                    irDpReg(2, false, 15, d, a, type, k);
                    return;
                }
                int b = R(i.b);
                if (irLow(d) && d == a && irLow(b)) { irRaw(static_cast<uint16_t>((type == 0 ? 0x4080u : type == 1 ? 0x40C0u : 0x4100u) | (b << 3) | d)); return; }
                irRaw32(static_cast<uint16_t>(0xFA00u | (type << 5) | a), static_cast<uint16_t>(0xF000u | (d << 8) | b));
                return;
            }
            case I_MUL: {
                int d = R(i.d), a = R(i.a), b = R(i.b);
                if (irLow(d) && irLow(a) && irLow(b) && (d == a || d == b)) {
                    irRaw(static_cast<uint16_t>(0x4340u | ((d == a ? b : a) << 3) | d)); return;
                }
                irRaw32(static_cast<uint16_t>(0xFB00u | a), static_cast<uint16_t>(0xF000u | (d << 8) | b));
                return;
            }
            case I_SDIV: case I_UDIV:
                irRaw32(static_cast<uint16_t>((i.op == I_SDIV ? 0xFB90u : 0xFBB0u) | R(i.a)), static_cast<uint16_t>(0xF0F0u | (R(i.d) << 8) | R(i.b)));
                return;
            case I_SMMUL:
                irRaw32(static_cast<uint16_t>(0xFB50u | R(i.a)), static_cast<uint16_t>(0xF000u | (R(i.d) << 8) | R(i.b)));
                return;
            case I_UMULH: {
                int lo = i.e >= 0 ? R(i.e) : -1;
                if (lo < 0 || lo == R(i.d)) throw IrUnsupported{"umull scratch"};
                irRaw32(static_cast<uint16_t>(0xFBA0u | R(i.a)), static_cast<uint16_t>((lo << 12) | (R(i.d) << 8) | R(i.b)));
                return;
            }
            case I_MLA: case I_MLS:
                irRaw32(static_cast<uint16_t>(0xFB00u | R(i.a)),
                        static_cast<uint16_t>((R(i.c) << 12) | (R(i.d) << 8) | (i.op == I_MLS ? 0x10u : 0u) | R(i.b)));
                return;
            case I_NEG: {
                int d = R(i.d), a = R(i.a);
                if (irLow(d) && irLow(a)) irRaw(static_cast<uint16_t>(0x4240u | (a << 3) | d));
                else irDpImm(14, false, a, d, 0);
                return;
            }
            case I_MVN: {
                int d = R(i.d), a = R(i.a);
                if (irLow(d) && irLow(a)) irRaw(static_cast<uint16_t>(0x43C0u | (a << 3) | d));
                else irDpReg(3, false, 15, d, a);
                return;
            }
            case I_SXTB: case I_SXTH: case I_UXTB: case I_UXTH: irExtend(i.op, R(i.d), R(i.a)); return;
            case I_CLZ: { int d = R(i.d), a = R(i.a); irRaw32(static_cast<uint16_t>(0xFAB0u | a), static_cast<uint16_t>(0xF080u | (d << 8) | a)); return; }
            case I_RBIT: { int d = R(i.d), a = R(i.a); irRaw32(static_cast<uint16_t>(0xFA90u | a), static_cast<uint16_t>(0xF0A0u | (d << 8) | a)); return; }
            case I_REV: {
                int d = R(i.d), a = R(i.a);
                if (irLow(d) && irLow(a)) irRaw(static_cast<uint16_t>(0xBA00u | (a << 3) | d));
                else irRaw32(static_cast<uint16_t>(0xFA90u | a), static_cast<uint16_t>(0xF080u | (d << 8) | a));
                return;
            }
            case I_UBFX: case I_SBFX: irBitfield(i.op == I_SBFX, R(i.d), R(i.a), static_cast<unsigned>(i.imm), i.width); return;
            case I_BFI: {
                int d = R(i.d), b = R(i.b);
                unsigned lsb = static_cast<unsigned>(i.imm), msb = lsb + i.width - 1u;
                irRaw32(static_cast<uint16_t>(0xF360u | b), static_cast<uint16_t>(((lsb >> 2) << 12) | (d << 8) | ((lsb & 3u) << 6) | msb));
                return;
            }
            case I_SETCC: {
                int d = R(i.d);
                if (!flagsFor(i)) irCompare(i);
                irIt(i.cc, 2, true);
                irMovImmInIt(d, 1);
                irMovImmInIt(d, 0);
                return;
            }
            case I_SELECT: {
                int d = R(i.d), c = R(i.c), e = R(i.e);
                if (!flagsFor(i)) irCompare(i);
                if (c == e) { irMovReg(d, c); return; }
                if (d == c) { irIt(static_cast<uint8_t>(i.cc ^ 1u), 1, false); irRaw(static_cast<uint16_t>(0x4600u | ((d & 8) << 4) | (e << 3) | (d & 7))); return; }
                if (d == e) { irIt(i.cc, 1, false); irRaw(static_cast<uint16_t>(0x4600u | ((d & 8) << 4) | (c << 3) | (d & 7))); return; }
                irIt(i.cc, 2, true);
                irRaw(static_cast<uint16_t>(0x4600u | ((d & 8) << 4) | (c << 3) | (d & 7)));
                irRaw(static_cast<uint16_t>(0x4600u | ((d & 8) << 4) | (e << 3) | (d & 7)));
                return;
            }
            case I_LOAD: case I_STORE: {
                const bool store = i.op == I_STORE;
                const int value = store ? i.c : i.d;
                int64_t off = i.imm + (i.obj >= 0 ? irObjOffset(i.obj) : 0);
                int base = i.a == kPSP ? kPSP : R(i.a);
                if (i.wb && irIsFp(value)) {
                    if (i.wb != 1 || i.imm != 4) throw IrUnsupported{"vfp writeback form"};
                    const int sreg = R(value);
                    irRaw32(static_cast<uint16_t>((store ? 0xECA0u : 0xECB0u) | ((sreg & 1) << 6) | base),
                            static_cast<uint16_t>(((sreg >> 1) << 12) | 0x0A01u));  // vldmia/vstmia base!, {s}
                    return;
                }
                if (i.wb) {
                    if (i.imm < -255 || i.imm > 255) throw IrUnsupported{"writeback form"};
                    const int t = R(value);
                    if (t == base) throw IrUnsupported{"writeback register clash"};
                    uint16_t op;
                    if (store) op = i.width == 4 ? 0xF840u : i.width == 2 ? 0xF820u : 0xF800u;
                    else op = i.width == 4 ? 0xF850u : i.width == 2 ? (i.sign ? 0xF930u : 0xF830u) : (i.sign ? 0xF910u : 0xF810u);
                    const uint32_t mag = static_cast<uint32_t>(i.imm < 0 ? -i.imm : i.imm);
                    const uint16_t puw = static_cast<uint16_t>(0x800u | (i.wb == 2 ? 0x400u : 0u) | (i.imm >= 0 ? 0x200u : 0u) | 0x100u);
                    irRaw32(static_cast<uint16_t>(op | base), static_cast<uint16_t>((t << 12) | puw | mag));
                    return;
                }
                if (irIsFp(value)) {
                    if (i.b >= 0) throw IrUnsupported{"indexed vldr"};
                    irFloatMemory(store, R(value), base, off);
                } else irMemory(store, i.width, i.sign, R(value), base, i.b >= 0 ? R(i.b) : -1, i.shAmt, off);
                return;
            }
            case I_CALL:
                if (!i.sym.empty()) { IrAsmItem c; c.kind = 2; c.sym = i.sym; c.size = 4; irAsm_.push_back(c); }
                else {
                    int t = R(i.a);
                    if (t == 14 || t == 15) throw IrUnsupported{"blx register"};
                    irRaw(static_cast<uint16_t>(0x4780u | (t << 3)));
                }
                return;
            case I_SAFEPOINT: {
                // push {r0, lr}; bl shared helper; pop {r0, lr}
                const std::string helper = ir_.usesFp ? "yield_fp" : "yield";
                ir_.helpers.insert(helper);
                irRaw(0xB501u);
                IrAsmItem c; c.kind = 2; c.sym = ".builtin." + helper; c.size = 4; irAsm_.push_back(c);
                irRaw32(0xE8BDu, 0x4001u);
                return;
            }
            case I_LEGACY: irEmitLegacy(i); return;
            case I_FADD: irVfp3(0xEE30u, 0x0A00u, R(i.d), R(i.a), R(i.b)); return;
            case I_FSUB: irVfp3(0xEE30u, 0x0A40u, R(i.d), R(i.a), R(i.b)); return;
            case I_FMUL: irVfp3(0xEE20u, 0x0A00u, R(i.d), R(i.a), R(i.b)); return;
            case I_FDIV: irVfp3(0xEE80u, 0x0A00u, R(i.d), R(i.a), R(i.b)); return;
            case I_FNEG: irVfp2(0xEEB1u, 0x0A40u, R(i.d), R(i.a)); return;
            case I_FABS: irVfp2(0xEEB0u, 0x0AC0u, R(i.d), R(i.a)); return;
            case I_FSQRT: irVfp2(0xEEB1u, 0x0AC0u, R(i.d), R(i.a)); return;
            case I_ITOF_S: irVfp2(0xEEB8u, 0x0AC0u, R(i.d), R(i.a)); return;
            case I_ITOF_U: irVfp2(0xEEB8u, 0x0A40u, R(i.d), R(i.a)); return;
            case I_FTOI_S: irVfp2(0xEEBDu, 0x0AC0u, R(i.d), R(i.a)); return;
            case I_FTOI_U: irVfp2(0xEEBCu, 0x0AC0u, R(i.d), R(i.a)); return;
            case I_FIMM: {
                uint32_t imm8;
                if (!irFloatImm(static_cast<uint32_t>(i.imm), &imm8)) throw IrUnsupported{"float immediate"};
                int d = R(i.d);
                irRaw32(static_cast<uint16_t>(0xEEB0u | ((d & 1) << 6) | (imm8 >> 4)), static_cast<uint16_t>(((d >> 1) << 12) | 0x0A00u | (imm8 & 15u)));
                return;
            }
            case I_TOF: { int d = R(i.d), a = R(i.a); irRaw32(static_cast<uint16_t>(0xEE00u | (d >> 1)), static_cast<uint16_t>((a << 12) | 0x0A10u | ((d & 1) << 7))); return; }
            case I_FROMF: { int d = R(i.d), a = R(i.a); irRaw32(static_cast<uint16_t>(0xEE10u | (a >> 1)), static_cast<uint16_t>((d << 12) | 0x0A10u | ((a & 1) << 7))); return; }
            case I_BR:
                if (i.t1 != nextBlock) irBranch(i.t1);
                return;
            case I_CONDBR: {
                if (flagsFor(i)) {
                    if (i.t2 == nextBlock) irBranch(i.t1, i.cc);
                    else if (i.t1 == nextBlock) irBranch(i.t2, static_cast<uint8_t>(i.cc ^ 1u));
                    else { irBranch(i.t1, i.cc); irBranch(i.t2); }
                    return;
                }
                // cbz/cbnz for a zero test of a low register
                if (!i.fcmp && !i.tst && i.b < 0 && i.imm == 0 && (i.cc == kCcEq || i.cc == kCcNe) && irLow(R(i.a))) {
                    int a = R(i.a);
                    if (i.t2 == nextBlock) { irCbz(a, i.t1, i.cc == kCcNe); return; }
                    if (i.t1 == nextBlock) { irCbz(a, i.t2, i.cc == kCcEq); return; }
                }
                irCompare(i);
                if (i.t2 == nextBlock) irBranch(i.t1, i.cc);
                else if (i.t1 == nextBlock) irBranch(i.t2, static_cast<uint8_t>(i.cc ^ 1u));
                else { irBranch(i.t1, i.cc); irBranch(i.t2); }
                return;
            }
            case I_RET: irEmitEpilogue(); return;
            case I_SWITCH: {
                const int a = R(i.a);
                if (a == kPSP || a == 15) throw IrUnsupported{"switch register"};
                if (i.b >= 0) irCompareCore(a, R(i.b), 0); else irCompareCore(a, -1, i.imm - 1);
                irBranch(i.t2, kCcHi);
                IrAsmItem t; t.kind = 5; t.reg = a; t.table = i.table;
                irAsm_.push_back(t);
                return;
            }
        }
        throw IrUnsupported{"instruction selection"};
    }


    void irEmitLegacy(const IrInst& inst) {
        IrLegacyCall& call = ir_.legacy.at(static_cast<size_t>(inst.imm));
        Expr* e = call.e;
        irMovReg(7, kPSP);  // the built-in emitter addresses its frame through r7
        ThumbEmitter temp;
        std::swap(out_, temp);
        pushScope();
        std::vector<ExprPtr> saved(e->args.size());
        const uint32_t oldBase = function_->scratchBase, oldBytes = function_->frameBytes;
        auto oldHomes = std::move(localRegisters_);
        localRegisters_.clear();
        const unsigned oldSpill = registerSpillDepth_;
        registerSpillDepth_ = 0;
        auto restore = [&]() {
            for (size_t k = 0; k < saved.size(); ++k) if (saved[k]) e->args[k] = std::move(saved[k]);
            function_->scratchBase = oldBase; function_->frameBytes = oldBytes;
            localRegisters_ = std::move(oldHomes);
            registerSpillDepth_ = oldSpill;
            popScope();
            std::swap(out_, temp);
        };
        try {
            for (size_t k = 0; k < e->args.size(); ++k) {
                if (call.slot[k] < 0) continue;
                const std::string name = std::string("\x01ir.arg.") + std::to_string(k);
                VariableLocation location{call.types[k], false,
                    static_cast<uint32_t>(irObjOffset(call.argsObj) + call.slot[k] * 4)};
                declareLocal(name, location, e->args[k]->where);
                auto synthetic = std::make_unique<Expr>();
                synthetic->kind = ExprKind::Variable;
                synthetic->text = name;
                synthetic->where = e->args[k]->where;
                saved[k] = std::move(e->args[k]);
                e->args[k] = std::move(synthetic);
            }
            function_->scratchBase = static_cast<uint32_t>(irObjOffset(call.scratchObj));
            function_->frameBytes = function_->scratchBase + call.scratchBytes;
            emitBuiltin(e, 0);
            out_.patch();
        } catch (const CompileError& error) {
            restore();
            throw IrUnsupported{std::string("legacy built-in: ") + error.what()};
        } catch (...) {
            restore();
            throw;
        }
        restore();
        if (temp.code.size() & 1u) throw IrUnsupported{"odd legacy code size"};
        for (size_t k = 0; k < temp.code.size(); k += 2)
            irRaw(static_cast<uint16_t>(temp.code[k] | (temp.code[k + 1] << 8)));
    }

    void irExtend(IrOpc op, int d, int a) {
        if (irLow(d) && irLow(a)) {
            uint16_t base = op == I_SXTB ? 0xB240u : op == I_SXTH ? 0xB200u : op == I_UXTB ? 0xB2C0u : 0xB280u;
            irRaw(static_cast<uint16_t>(base | (a << 3) | d));
            return;
        }
        uint16_t first = op == I_SXTB ? 0xFA4Fu : op == I_SXTH ? 0xFA0Fu : op == I_UXTB ? 0xFA5Fu : 0xFA1Fu;
        irRaw32(first, static_cast<uint16_t>(0xF080u | (d << 8) | a));
    }
    void irBitfield(bool isSigned, int d, int a, unsigned lsb, unsigned width) {
        if (!width || lsb + width > 32u) throw IrUnsupported{"bit-field"};
        irRaw32(static_cast<uint16_t>((isSigned ? 0xF340u : 0xF3C0u) | a),
                static_cast<uint16_t>(((lsb >> 2) << 12) | (d << 8) | ((lsb & 3u) << 6) | (width - 1u)));
    }

    // Resolve branch sizes (monotonically growing) and produce final halfwords.
    // A label followed only by an unconditional branch is an alias of its
    // target; branches to it are retargeted and an unreferenced jump-only
    // block that cannot be fallen into is dropped.
    void irThreadAssembly() {
        std::unordered_map<int, int> alias;
        for (size_t k = 0; k < irAsm_.size(); ++k) {
            if (irAsm_[k].kind != 3) continue;
            size_t j = k + 1;
            while (j < irAsm_.size() && irAsm_[j].kind == 3) ++j;
            if (j < irAsm_.size() && irAsm_[j].kind == 1 && irAsm_[j].cc == kCcAl && !irAsm_[j].nonzero && irAsm_[j].target != irAsm_[k].target)
                alias[irAsm_[k].target] = irAsm_[j].target;
        }
        auto resolve = [&](int label) {
            for (int guard = 0; guard < 32; ++guard) {
                auto it = alias.find(label);
                if (it == alias.end()) break;
                label = it->second;
            }
            return label;
        };
        for (auto& it : irAsm_) {
            if (it.kind == 1 || it.kind == 4) it.target = resolve(it.target);
            if (it.kind == 5) for (int& t : it.table) t = resolve(t);
        }
        // drop "label: b X" blocks that are now unreferenced and not fallen into
        std::set<int> referenced;
        for (auto& it : irAsm_) {
            if (it.kind == 1 || it.kind == 4) referenced.insert(it.target);
            if (it.kind == 5) for (int t : it.table) referenced.insert(t);
        }
        std::vector<IrAsmItem> out;
        for (size_t k = 0; k < irAsm_.size(); ++k) {
            const IrAsmItem& it = irAsm_[k];
            if (it.kind == 3 && !referenced.count(it.target) && alias.count(it.target) && !out.empty()) {
                // the previous emitted item must not fall through
                const IrAsmItem& prev = out.back();
                bool barrier = false;
                if (prev.kind == 1 && prev.cc == kCcAl) barrier = true;
                if (prev.kind == 0 && !prev.hw.empty()) {
                    uint16_t h = prev.hw.back();
                    if (h == 0x4770u || (h & 0xFF00u) == 0xBD00u) barrier = true;                 // bx lr / pop {..,pc}
                    if (prev.hw.size() >= 2 && prev.hw[prev.hw.size() - 2] == 0xE8BDu && (h & 0x8000u)) barrier = true;  // ldmia.w {..,pc}
                }
                size_t j = k + 1;
                while (j < irAsm_.size() && irAsm_[j].kind == 3 && !referenced.count(irAsm_[j].target)) ++j;
                if (barrier && j < irAsm_.size() && irAsm_[j].kind == 1 && irAsm_[j].cc == kCcAl && j == k + 1) {
                    ++k;  // skip label and its branch
                    continue;
                }
            }
            out.push_back(it);
        }
        irAsm_ = std::move(out);
    }

    void irAssemble(std::vector<uint16_t>& code, std::vector<std::pair<uint32_t, std::string>>& calls) {
        irThreadAssembly();
        // Which jump-table targets lie before their table follows from the
        // item order alone. Deciding it from label positions used the
        // previous round's positions for labels after the table, which are
        // stale once branches ahead of it grow: a stub was reserved that the
        // encoder never emitted, and every later label was 4 bytes off.
        irLabelOrder_.clear();
        for (size_t k = 0; k < irAsm_.size(); ++k) {
            irAsm_[k].order = static_cast<uint32_t>(k);
            if (irAsm_[k].kind == 3) irLabelOrder_[irAsm_[k].target] = static_cast<uint32_t>(k);
        }
        std::unordered_map<int, uint32_t> labels;
        bool settled = false;
        for (int round = 0; round < 32; ++round) {
            uint32_t at = 0;
            for (auto& it : irAsm_) {
                it.at = at;
                if (it.kind == 0) at += static_cast<uint32_t>(it.hw.size()) * 2u;
                else if (it.kind == 3) labels[it.target] = at;
                else if (it.kind == 5) at += irTableBytes(it, labels);
                else at += static_cast<uint32_t>(it.size);
            }
            bool changed = false;
            for (auto& it : irAsm_) {
                if (it.kind != 5 || it.halfwords) continue;
                const uint32_t base = it.at + 4u;
                for (int t : it.table) {
                    auto f = labels.find(t);
                    int64_t target = f == labels.end() ? base : f->second;
                    if (irBeforeTable(it, t)) target = base + 2u * it.table.size() + 512u;  // stubs follow the table
                    if ((target - base) / 2 > 255) { it.halfwords = true; changed = true; }  // TBH: lay out again
                }
            }
            for (auto& it : irAsm_) {
                if (it.kind != 1 && it.kind != 4) continue;
                int64_t delta = static_cast<int64_t>(labels.at(it.target)) - static_cast<int64_t>(it.at + 4u);
                int need = it.size;
                if (it.kind == 1) {
                    if (it.nonzero) continue;  // fixed 32-bit branch
                    if (it.cc == kCcAl) need = (delta >= -2048 && delta <= 2046) ? 2 : 4;
                    else need = (delta >= -256 && delta <= 254) ? 2 : 4;
                } else if (delta >= 0 && delta <= 126) need = 2;
                else {
                    // cmp r,#0 then a conditional branch from it.at + 2
                    int64_t bdelta = static_cast<int64_t>(labels.at(it.target)) - static_cast<int64_t>(it.at + 6u);
                    need = (bdelta >= -256 && bdelta <= 254) ? 4 : 6;
                }
                if (need > it.size) { it.size = need; changed = true; }
            }
            if (!changed) { settled = true; break; }
        }
        if (!settled) throw IrUnsupported{"layout did not settle"};
        code.clear();
        for (auto& it : irAsm_) {
            if (it.kind == 0) { code.insert(code.end(), it.hw.begin(), it.hw.end()); continue; }
            if (it.kind == 3) {
                // Every branch and table entry was encoded against the layout:
                // a label the code does not reach exactly there is a layout
                // bug, so fall back to the plain emitter for this function.
                if (labels.at(it.target) != static_cast<uint32_t>(code.size()) * 2u) throw IrUnsupported{"label position"};
                continue;
            }
            if (it.kind == 2) { calls.push_back({static_cast<uint32_t>(code.size()) * 2u, it.sym}); code.push_back(0); code.push_back(0); continue; }
            if (it.kind == 5) { irEncodeTable(code, it, labels); continue; }
            const uint32_t here = static_cast<uint32_t>(code.size()) * 2u;
            const int64_t target = labels.at(it.target);
            if (it.kind == 4) {
                if (it.size == 2) {
                    int64_t delta = target - (here + 4);
                    code.push_back(static_cast<uint16_t>((it.nonzero ? 0xB900u : 0xB100u) | (((delta >> 6) & 1) << 9) | (((delta >> 1) & 31) << 3) | it.reg));
                } else {
                    code.push_back(static_cast<uint16_t>(0x2800u | (it.reg << 8)));  // cmp r,#0
                    irEncodeBranch(code, here + 2u, target, it.nonzero ? kCcNe : kCcEq, it.size - 2);
                }
                continue;
            }
            irEncodeBranch(code, here, target, it.cc, it.size);
        }
    }
    // TBB/TBH, its table (bytes padded to a halfword), then B.W stubs for
    // targets placed before the table (table offsets are unsigned).
    bool irBeforeTable(const IrAsmItem& it, int t) const {
        auto o = irLabelOrder_.find(t);
        return o != irLabelOrder_.end() && o->second < it.order;
    }
    std::vector<int> irBackwardTargets(const IrAsmItem& it, const std::unordered_map<int, uint32_t>&) const {
        std::vector<int> back;
        for (int t : it.table)
            if (irBeforeTable(it, t) && std::find(back.begin(), back.end(), t) == back.end()) back.push_back(t);
        return back;
    }
    uint32_t irTableBytes(const IrAsmItem& it, const std::unordered_map<int, uint32_t>& labels) const {
        const uint32_t n = static_cast<uint32_t>(it.table.size());
        const uint32_t tableBytes = it.halfwords ? 2u * n : ((n + 1u) & ~1u);
        return 4u + tableBytes + 4u * static_cast<uint32_t>(irBackwardTargets(it, labels).size());
    }
    void irEncodeTable(std::vector<uint16_t>& code, const IrAsmItem& it, const std::unordered_map<int, uint32_t>& labels) {
        const uint32_t start = static_cast<uint32_t>(code.size()) * 2u;
        if (start != it.at) throw IrUnsupported{"table position"};
        code.push_back(0xE8DFu);
        code.push_back(static_cast<uint16_t>((it.halfwords ? 0xF010u : 0xF000u) | it.reg));
        const uint32_t base = start + 4u;
        const uint32_t n = static_cast<uint32_t>(it.table.size());
        const uint32_t tableBytes = it.halfwords ? 2u * n : ((n + 1u) & ~1u);
        std::vector<int> back = irBackwardTargets(it, labels);
        std::vector<uint32_t> entries;
        for (int t : it.table) {
            uint32_t target = labels.at(t);
            auto b = std::find(back.begin(), back.end(), t);
            if (b != back.end()) target = base + tableBytes + 4u * static_cast<uint32_t>(b - back.begin());
            const uint32_t off = (target - base) / 2u;
            if ((target - base) & 1u || off > (it.halfwords ? 0xFFFFu : 0xFFu)) throw IrUnsupported{"table range"};
            entries.push_back(off);
        }
        if (it.halfwords) for (uint32_t e : entries) code.push_back(static_cast<uint16_t>(e));
        else {
            for (size_t k = 0; k < entries.size(); k += 2)
                code.push_back(static_cast<uint16_t>(entries[k] | ((k + 1 < entries.size() ? entries[k + 1] : 0u) << 8)));
        }
        for (int t : back) {
            const uint32_t here = static_cast<uint32_t>(code.size()) * 2u;
            irEncodeBranch(code, here, labels.at(t), kCcAl, 4);
        }
    }

    void irEncodeBranch(std::vector<uint16_t>& code, uint32_t here, int64_t target, uint8_t cc, int size) {
        int64_t delta = target - static_cast<int64_t>(here + 4u);
        if (size == 2) {
            if (cc == kCcAl) code.push_back(static_cast<uint16_t>(0xE000u | ((delta >> 1) & 0x7FF)));
            else code.push_back(static_cast<uint16_t>(0xD000u | (cc << 8) | ((delta >> 1) & 0xFF)));
            return;
        }
        if (cc == kCcAl) {
            if (delta < -16777216ll || delta > 16777214ll) throw IrUnsupported{"branch range"};
            uint32_t bits = static_cast<uint32_t>(delta) & 0x01FFFFFFu;
            uint32_t s = (bits >> 24) & 1u, i1 = (bits >> 23) & 1u, i2 = (bits >> 22) & 1u;
            uint32_t j1 = (~(i1 ^ s)) & 1u, j2 = (~(i2 ^ s)) & 1u;
            code.push_back(static_cast<uint16_t>(0xF000u | (s << 10) | ((bits >> 12) & 0x3FFu)));
            code.push_back(static_cast<uint16_t>(0x9000u | (j1 << 13) | (j2 << 11) | ((bits >> 1) & 0x7FFu)));
            return;
        }
        if (delta < -1048576ll || delta > 1048574ll) throw IrUnsupported{"conditional branch range"};
        uint32_t bits = static_cast<uint32_t>(delta) & 0x1FFFFFu;
        uint32_t s = (bits >> 20) & 1u, j2 = (bits >> 19) & 1u, j1 = (bits >> 18) & 1u;
        code.push_back(static_cast<uint16_t>(0xF000u | (s << 10) | (cc << 6) | ((bits >> 12) & 0x3Fu)));
        code.push_back(static_cast<uint16_t>(0x8000u | (j1 << 13) | (j2 << 11) | ((bits >> 1) & 0x7FFu)));
    }

    // Block layout: chain each block to its preferred fall-through successor
    // (the branch target, or the false edge of a conditional branch); cold
    // yield blocks go last.
    std::vector<int> irBlockOrder() {
        const int nb = static_cast<int>(ir_.blocks.size());
        std::vector<char> placed(nb, 0);
        auto eligible = [&](int n) {
            return n >= 0 && n < nb && !placed[n] && ir_.blocks[n].reachable && !ir_.blocks[n].ins.empty() && !irCold_.count(n);
        };
        std::vector<int> order;
        for (int start = 0; start < nb; ++start) {
            int n = start;
            while (eligible(n)) {
                placed[n] = 1;
                order.push_back(n);
                const IrInst& t = ir_.blocks[n].ins.back();
                int next = -1;
                if (t.op == I_BR) next = t.t1;
                else if (t.op == I_CONDBR) {
                    // stay inside loops: prefer the deeper successor, then the false edge
                    const int d1 = eligible(t.t1) ? ir_.blocks[t.t1].depth : -1;
                    const int d2 = eligible(t.t2) ? ir_.blocks[t.t2].depth : -1;
                    next = d1 > d2 ? t.t1 : (eligible(t.t2) ? t.t2 : t.t1);
                }
                // a loop latch should not pull the exit ahead of other blocks; fine either way
                n = next;
            }
        }
        for (int n = 0; n < nb; ++n)
            if (!placed[n] && ir_.blocks[n].reachable && !ir_.blocks[n].ins.empty()) order.push_back(n);
        return order;
    }

    void irEmitFunctionBody(std::vector<uint16_t>& code, std::vector<std::pair<uint32_t, std::string>>& calls) {
        irAsm_.clear(); irSlowStubs_.clear();
        std::vector<int> order = irBlockOrder();
        irNextLabel_ = static_cast<int>(ir_.blocks.size());
        irComputeFrame();
        irEmitPrologue();
        for (size_t k = 0; k < order.size(); ++k) {
            const int block = order[k];
            const int next = k + 1 < order.size() ? order[k + 1] : -1;
            irLabelHere(block);
            const auto& ins = ir_.blocks[block].ins;
            for (size_t q = 0; q < ins.size(); ++q) {
                const IrInst& i = ins[q];
                irWantFlags_ = false;
                if (q + 1 < ins.size() && i.d >= 0 && !irIsFp(i.d) && (irIsAlu(i.op) || i.op == I_NEG || i.op == I_MVN)) {
                    const IrInst& n = ins[q + 1];
                    if ((n.op == I_CONDBR || n.op == I_SELECT || n.op == I_SETCC) && !n.tst && !n.fcmp && n.b < 0 && n.imm == 0 &&
                        (n.cc == kCcEq || n.cc == kCcNe) && n.a == i.d &&
                        !(n.op == I_CONDBR && irLow(irR(n.a)) && ((n.t2 == next && false)))) irWantFlags_ = true;
                }
                irSelectInstruction(i, next);
                irWantFlags_ = false;
            }
        }
        irAssemble(code, calls);
    }

    // ---------------------------------------------------------------- driver
    bool irDebug_ = std::getenv("NARMCC_IR_DEBUG") != nullptr;

    bool irTryEmitFunction(Function& function) {
        if (optimizationLevel_ < 1 || std::getenv("NARMCC_NO_IR")) return false;
        std::vector<uint16_t> code;
        std::vector<std::pair<uint32_t, std::string>> calls;
        irR11Reserved_ = !(fastData_.empty() && !fastBssBytes_);
        try {
            function_ = &function;
            scopes_.clear();
            irInlineStack_.assign(1, function.name);
            irInlinedInstructions_ = 0;
            irLowerFunction(function);
            irBuildCfg();
            irCoalesceCopies();
            irThreadJumps();
            for (int pass = 0; pass < 2; ++pass) {
                irLocalValueNumbering();
                irDeadCode();
                irCombine();
                irDeadCode();
            }
            irIfConvert();
            irThreadJumps();
            irLocalValueNumbering();
            irDeadCode();
            irHoistInvariants();
            irLocalValueNumbering();
            irDeadCode();
            irPromoteGlobals();
            irLocalValueNumbering();
            irDeadCode();
            irDump("before strength reduction");
            irStrengthReduce();
            irDump("after strength reduction");
            irDeadCode();
            irLocalValueNumbering();
            irDeadCode();
            irWriteback();
            irThreadJumps();
            irLayoutObjects();
            irLegalize();
            irBuildCfg();
            irHoistInvariants();
            irThreadJumps();
            irFindLoops();
            irDump("before allocation");
            irAllocate();
            irEmitFunctionBody(code, calls);
        } catch (const IrUnsupported& why) {
            if (irDebug_) std::fprintf(stderr, "narmcc-ir: %s: fallback (%s)\n", function.name.c_str(), why.reason.c_str());
            scopes_.clear();
            return false;
        } catch (const CompileError& error) {
            if (irDebug_) std::fprintf(stderr, "narmcc-ir: %s: fallback (compile error: %s)\n", function.name.c_str(), error.what());
            scopes_.clear();
            return false;
        }
        scopes_.clear();
        if (irDebug_) std::fprintf(stderr, "narmcc-ir: %s: %zu bytes\n", function.name.c_str(), code.size() * 2u);
        // commit
        functionOffsets_[function.name] = out_.offset();
        if (const char* map = std::getenv("NARMCC_MAP")) {
            if (FILE* f = std::fopen(map, "a")) { std::fprintf(f, "%s %08x %s\n", codeSectionName(emittingSection_), unsigned(out_.offset()), function.name.c_str()); std::fclose(f); }
        }
        out_.label(functionLabel(function.name));
        size_t next = 0;
        for (const auto& [offset, sym] : calls) {
            for (; next * 2u < offset; ++next) out_.emit16(code[next]);
            out_.call(sym);
            next += 2;
        }
        for (; next < code.size(); ++next) out_.emit16(code[next]);
        for (const NativeImport& imp : ir_.imports) imports_.insert(imp);
        for (const std::string& h : ir_.helpers) memoryHelpers_.insert(h);
        if (ir_.usesFp) usesFpu_ = true;
        function_ = nullptr;
        return true;
    }
