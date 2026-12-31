    // =====================================================================
    // IR analysis and middle-end optimization
    // =====================================================================

    // NARMCC_IR_DUMP=<function> prints the IR after each named stage.
    void irDump(const char* stage) {
        const char* want = std::getenv("NARMCC_IR_DUMP");
        if (!want || !function_ || (std::strcmp(want, "*") && function_->name != want)) return;
        static const char* names[] = {"nop", "imm", "copy", "add", "sub", "rsb", "mul", "sdiv", "udiv", "and", "orr", "eor", "bic",
            "lsl", "lsr", "asr", "neg", "mvn", "sxtb", "sxth", "uxtb", "uxth", "clz", "rbit", "rev", "ubfx", "sbfx", "bfi", "mla",
            "mls", "smmul", "umulh", "setcc", "select", "load", "store", "frameaddr", "call", "safepoint", "legacy", "fadd", "fsub", "fmul",
            "fdiv", "fneg", "fabs", "fsqrt", "fimm", "itof_s", "itof_u", "ftoi_s", "ftoi_u", "tof", "fromf", "br", "condbr", "ret", "switch"};
        auto v = [&](int x) -> std::string {
            if (x < 0) return "-";
            if (x < 16) return "r" + std::to_string(x);
            if (x < kFirstVreg) return "s" + std::to_string(x - 16);
            return (irIsFp(x) ? "f" : "v") + std::to_string(x);
        };
        std::fprintf(stderr, "=== %s: %s\n", function_->name.c_str(), stage);
        for (size_t n = 0; n < ir_.blocks.size(); ++n) {
            const auto& b = ir_.blocks[n];
            if (!b.reachable || b.ins.empty()) continue;
            std::fprintf(stderr, "B%zu (depth %d) preds:", n, b.depth);
            for (int p : b.pred) std::fprintf(stderr, " B%d", p);
            std::fprintf(stderr, "\n");
            for (const IrInst& i : b.ins) {
                std::fprintf(stderr, "    %s d=%s a=%s b=%s c=%s e=%s imm=%lld cc=%d w=%d%s%s%s sh=%d/%d obj=%d t=%d/%d %s\n",
                    names[i.op], v(i.d).c_str(), v(i.a).c_str(), v(i.b).c_str(), v(i.c).c_str(), v(i.e).c_str(),
                    static_cast<long long>(i.imm), i.cc, i.width, i.sign ? " sign" : "", i.vol ? " vol" : "",
                    i.wb ? (i.wb == 1 ? " post" : " pre") : "", i.shType, i.shAmt, i.obj, i.t1, i.t2, i.sym.c_str());
            }
        }
    }


    // t = op ...; v = COPY t  ->  v = op ...  when t has no other use and v is
    // untouched in between.  Exposes "i = i + 1" for induction analysis.
    void irCoalesceCopies() {
        IrFunction& fn = ir_;
        std::vector<int> defCount(fn.vregs.size(), 0), uses(fn.vregs.size(), 0);
        for (auto& b : fn.blocks)
            for (auto& i : b.ins) { irForDefs(i, [&](int v) { ++defCount[v]; }); irForUses(i, [&](int v) { ++uses[v]; }); }
        for (auto& b : fn.blocks) {
            auto& ins = b.ins;
            std::unordered_map<int, int> defAt;
            for (size_t k = 0; k < ins.size(); ++k) {
                IrInst& i = ins[k];
                if (i.op == I_COPY && i.d >= kFirstVreg && i.a >= kFirstVreg && i.d != i.a && irIsFp(i.d) == irIsFp(i.a) &&
                    defCount[i.a] == 1 && uses[i.a] == 1 && defAt.count(i.a)) {
                    const int at = defAt[i.a];
                    IrInst& def = ins[at];
                    bool clean = def.op != I_BFI && !def.wb && def.op != I_CALL && def.d == i.a && def.e < 0 && def.op != I_UMULH;
                    for (size_t j = at + 1; j < k && clean; ++j) {
                        irForUses(ins[j], [&](int v) { if (v == i.d) clean = false; });
                        irForDefs(ins[j], [&](int v) { if (v == i.d) clean = false; });
                    }
                    if (clean) { def.d = i.d; i.op = I_NOP; continue; }
                }
                irForDefs(i, [&](int v) { defAt[v] = static_cast<int>(k); });
            }
            ins.erase(std::remove_if(ins.begin(), ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), ins.end());
        }
    }

    bool irR11Reserved_ = false;
    std::set<int> irPreheaders_;

    bool irTracked(int v) const {
        if (v < 0) return false;
        if (v >= kFirstVreg || v >= kPS0) return true;
        if (v == 8 || v == kPR9 || v == kPR10 || v == kPSP || v == 15) return false;
        if (v == kPR11 && irR11Reserved_) return false;
        return true;
    }

    static bool irIsTerminator(IrOpc op) { return op == I_BR || op == I_CONDBR || op == I_RET || op == I_SWITCH; }
    static bool irIsAlu(IrOpc op) {
        return (op >= I_ADD && op <= I_ASR) || op == I_SMMUL || op == I_UMULH;
    }
    static bool irIsUnary(IrOpc op) {
        return (op >= I_NEG && op <= I_REV) || op == I_UBFX || op == I_SBFX || op == I_FNEG || op == I_FABS ||
               op == I_FSQRT || (op >= I_ITOF_S && op <= I_FROMF);
    }
    static bool irIsFAlu(IrOpc op) { return op >= I_FADD && op <= I_FDIV; }
    bool irPure(const IrInst& i) const {
        switch (i.op) {
            case I_IMM: case I_FIMM: case I_COPY: case I_FRAMEADDR: case I_SETCC: case I_SELECT:
            case I_MLA: case I_MLS: case I_BFI: return true;
            case I_LOAD: return !i.vol && !i.wb;
            default: return irIsAlu(i.op) || irIsUnary(i.op) || irIsFAlu(i.op);
        }
    }

    template <typename F> void irForUses(const IrInst& i, F&& f) const {
        switch (i.op) {
            case I_NOP: case I_IMM: case I_FIMM: case I_FRAMEADDR: case I_SAFEPOINT: case I_LEGACY: case I_BR: return;
            case I_BFI: f(i.d); f(i.b); return;
            case I_MLA: case I_MLS: f(i.a); f(i.b); f(i.c); return;
            case I_SELECT: f(i.a); if (i.b >= 0) f(i.b); f(i.c); f(i.e); return;
            case I_STORE: f(i.a); if (i.b >= 0) f(i.b); f(i.c); return;
            case I_CALL:
                if (i.a >= 0) f(i.a);
                for (int r = 0; r < i.nargs; ++r) f(kPR0 + r);
                return;
            case I_RET: if (i.hasResult) f(kPR0); return;
            default:
                if (i.a >= 0) f(i.a);
                if (i.b >= 0) f(i.b);
                return;
        }
    }
    template <typename F> void irForDefs(const IrInst& i, F&& f) const {
        switch (i.op) {
            case I_STORE: if (i.wb) f(i.a); return;
            case I_LOAD: f(i.d); if (i.wb) f(i.a); return;
            case I_BR: case I_CONDBR: case I_RET: case I_SWITCH: case I_NOP: case I_SAFEPOINT: return;
            case I_CALL:
                for (int r : {0, 1, 2, 3, 12, 14}) f(r);
                for (int s = 0; s < 16; ++s) f(kPS0 + s);
                return;
            case I_LEGACY:
                for (int r : {0, 1, 2, 3, 4, 5, 7, 12, 14}) f(r);
                for (int s = 0; s < 16; ++s) f(kPS0 + s);
                return;
            case I_UMULH: f(i.d); if (i.e >= 0) f(i.e); return;
            default: if (i.d >= 0) f(i.d); return;
        }
    }
    // Uses rewritable in place (excluding tied/implicit operands).
    template <typename F> void irMapUses(IrInst& i, F&& f) {
        switch (i.op) {
            case I_NOP: case I_IMM: case I_FIMM: case I_FRAMEADDR: case I_SAFEPOINT: case I_LEGACY: case I_BR: case I_RET: return;
            case I_BFI: i.b = f(i.b); return;
            case I_MLA: case I_MLS: i.a = f(i.a); i.b = f(i.b); i.c = f(i.c); return;
            case I_SELECT: i.a = f(i.a); if (i.b >= 0) i.b = f(i.b); i.c = f(i.c); i.e = f(i.e); return;
            case I_STORE: if (!i.wb) i.a = f(i.a); if (i.b >= 0) i.b = f(i.b); i.c = f(i.c); return;
            case I_LOAD: if (!i.wb) i.a = f(i.a); if (i.b >= 0) i.b = f(i.b); return;
            case I_CALL: if (i.a >= 0) i.a = f(i.a); return;
            default:
                if (i.a >= 0) i.a = f(i.a);
                if (i.b >= 0) i.b = f(i.b);
                return;
        }
    }

    void irBuildCfg() {
        IrFunction& fn = ir_;
        for (auto& b : fn.blocks) { b.succ.clear(); b.pred.clear(); }
        for (size_t n = 0; n < fn.blocks.size(); ++n) {
            auto& b = fn.blocks[n];
            if (b.ins.empty() || !irIsTerminator(b.ins.back().op)) {
                // a block that falls off its end only arises from unreachable lowering tails
                IrInst r; r.op = I_RET; r.hasResult = false;
                if (!function_->returnType.isVoid()) {
                    IrInst z; z.op = I_IMM; z.d = kPR0; z.imm = 0; b.ins.push_back(z); r.hasResult = true;
                }
                b.ins.push_back(r);
            }
            const IrInst& t = b.ins.back();
            if (t.op == I_BR) b.succ.push_back(t.t1);
            else if (t.op == I_CONDBR) { b.succ.push_back(t.t1); if (t.t2 != t.t1) b.succ.push_back(t.t2); }
            else if (t.op == I_SWITCH) {
                b.succ.push_back(t.t2);
                for (int x : t.table) if (std::find(b.succ.begin(), b.succ.end(), x) == b.succ.end()) b.succ.push_back(x);
            }
        }
        // reachability
        std::vector<char> seen(fn.blocks.size(), 0);
        std::vector<int> work{0}; seen[0] = 1;
        while (!work.empty()) {
            int n = work.back(); work.pop_back();
            for (int s : fn.blocks[n].succ) if (!seen[s]) { seen[s] = 1; work.push_back(s); }
        }
        for (size_t n = 0; n < fn.blocks.size(); ++n) {
            fn.blocks[n].reachable = seen[n] != 0;
            if (!seen[n]) { fn.blocks[n].ins.clear(); fn.blocks[n].succ.clear(); }
        }
        for (size_t n = 0; n < fn.blocks.size(); ++n)
            for (int s : fn.blocks[n].succ) fn.blocks[s].pred.push_back(static_cast<int>(n));
    }

    // Retarget jumps through blocks that only branch elsewhere.
    void irThreadJumps() {
        IrFunction& fn = ir_;
        auto final = [&](int b) {
            for (int guard = 0; guard < 64; ++guard) {
                auto& ins = fn.blocks[b].ins;
                if (b != 0 && ins.size() == 1u && ins[0].op == I_BR && ins[0].t1 != b) b = ins[0].t1;
                else break;
            }
            return b;
        };
        for (auto& b : fn.blocks) {
            if (!b.reachable || b.ins.empty()) continue;
            IrInst& t = b.ins.back();
            if (t.op == I_BR) t.t1 = final(t.t1);
            else if (t.op == I_CONDBR) {
                t.t1 = final(t.t1); t.t2 = final(t.t2);
                if (t.t1 == t.t2) { IrInst br; br.op = I_BR; br.t1 = t.t1; t = br; }
            } else if (t.op == I_SWITCH) {
                t.t2 = final(t.t2);
                for (int& x : t.table) x = final(x);
            }
        }
        irBuildCfg();
        // merge a block into its single predecessor when that is its only successor
        for (size_t n = 0; n < fn.blocks.size(); ++n) {
            auto& b = fn.blocks[n];
            if (!b.reachable) continue;
            while (b.ins.back().op == I_BR) {
                int s = b.ins.back().t1;
                if (s == 0 || s == static_cast<int>(n) || fn.blocks[s].pred.size() != 1u) break;
                b.ins.pop_back();
                auto& other = fn.blocks[s];
                b.ins.insert(b.ins.end(), other.ins.begin(), other.ins.end());
                other.ins.clear();
                other.reachable = false;
                irBuildCfg();
            }
        }
    }

    // ---------------------------------------------------------------- liveness
    struct IrBits {
        std::vector<uint64_t> w;
        void resize(size_t n) { w.assign((n + 63) / 64, 0); }
        bool get(int i) const { return (w[static_cast<size_t>(i) >> 6] >> (i & 63)) & 1u; }
        void set(int i) { w[static_cast<size_t>(i) >> 6] |= uint64_t(1) << (i & 63); }
        void clear(int i) { w[static_cast<size_t>(i) >> 6] &= ~(uint64_t(1) << (i & 63)); }
        bool orWith(const IrBits& o) {
            bool changed = false;
            for (size_t k = 0; k < w.size(); ++k) { uint64_t n = w[k] | o.w[k]; if (n != w[k]) { w[k] = n; changed = true; } }
            return changed;
        }
        template <typename F> void each(F&& f) const {
            for (size_t k = 0; k < w.size(); ++k) {
                uint64_t x = w[k];
                while (x) { int bit = __builtin_ctzll(x); f(static_cast<int>(k * 64 + bit)); x &= x - 1; }
            }
        }
    };
    std::vector<IrBits> irLiveIn_, irLiveOut_;

    void irLiveness() {
        IrFunction& fn = ir_;
        const size_t nv = fn.vregs.size(), nb = fn.blocks.size();
        std::vector<IrBits> use(nb), def(nb);
        irLiveIn_.assign(nb, IrBits{}); irLiveOut_.assign(nb, IrBits{});
        for (size_t n = 0; n < nb; ++n) {
            use[n].resize(nv); def[n].resize(nv); irLiveIn_[n].resize(nv); irLiveOut_[n].resize(nv);
            for (const IrInst& i : fn.blocks[n].ins) {
                irForUses(i, [&](int v) { if (irTracked(v) && !def[n].get(v)) use[n].set(v); });
                irForDefs(i, [&](int v) { if (irTracked(v)) def[n].set(v); });
            }
        }
        bool changed = true;
        while (changed) {
            changed = false;
            for (size_t k = nb; k-- > 0;) {
                if (!fn.blocks[k].reachable) continue;
                IrBits out; out.resize(nv);
                for (int s : fn.blocks[k].succ) out.orWith(irLiveIn_[s]);
                IrBits in = out;
                for (size_t w = 0; w < in.w.size(); ++w) in.w[w] = use[k].w[w] | (out.w[w] & ~def[k].w[w]);
                if (in.w != irLiveIn_[k].w) { irLiveIn_[k] = std::move(in); changed = true; }
                irLiveOut_[k] = std::move(out);
            }
        }
    }

    // Values used only by their own (pure) definitions, e.g. a counter
    // whose exit test was replaced, are dead even though they are live.
    bool irDeadCycles() {
        std::vector<int> otherUses(ir_.vregs.size(), 0);
        std::vector<char> pinned(ir_.vregs.size(), 0);
        for (auto& b : ir_.blocks) {
            if (!b.reachable) continue;
            for (auto& i : b.ins) {
                std::vector<int> defs;
                irForDefs(i, [&](int v) { defs.push_back(v); });
                irForUses(i, [&](int v) { if (std::find(defs.begin(), defs.end(), v) == defs.end()) ++otherUses[v]; });
                if (!irPure(i)) for (int v : defs) pinned[v] = 1;
            }
        }
        bool changed = false;
        for (auto& b : ir_.blocks) {
            for (auto& i : b.ins) {
                if (!irPure(i) || i.d < kFirstVreg) continue;
                bool dead = true;
                irForDefs(i, [&](int v) { if (v < kFirstVreg || otherUses[v] || pinned[v]) dead = false; });
                if (dead) { i.op = I_NOP; changed = true; }
            }
            b.ins.erase(std::remove_if(b.ins.begin(), b.ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), b.ins.end());
        }
        return changed;
    }

    bool irDeadCode() {
        bool any = false;
        for (int round = 0; round < 8; ++round) {
            irLiveness();
            bool changed = irDeadCycles();
            for (size_t n = 0; n < ir_.blocks.size(); ++n) {
                auto& b = ir_.blocks[n];
                if (!b.reachable) continue;
                IrBits live = irLiveOut_[n];
                for (size_t k = b.ins.size(); k-- > 0;) {
                    IrInst& i = b.ins[k];
                    bool needed = !irPure(i) || i.op == I_NOP;
                    if (!needed) {
                        bool used = false;
                        irForDefs(i, [&](int v) { if (!irTracked(v) || live.get(v)) used = true; });
                        if (i.op == I_COPY && i.d == i.a) used = false;
                        needed = used;
                    }
                    if (!needed) { i.op = I_NOP; changed = true; continue; }
                    if (i.op == I_NOP) continue;
                    irForDefs(i, [&](int v) { if (irTracked(v)) live.clear(v); });
                    irForUses(i, [&](int v) { if (irTracked(v)) live.set(v); });
                }
                b.ins.erase(std::remove_if(b.ins.begin(), b.ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), b.ins.end());
            }
            any = any || changed;
            if (!changed) break;
        }
        return any;
    }

    // ---------------------------------------------------------------- constants
    static bool irFold(IrOpc op, uint32_t a, uint32_t b, uint32_t& r) {
        switch (op) {
            case I_ADD: r = a + b; return true;
            case I_SUB: r = a - b; return true;
            case I_RSB: r = b - a; return true;
            case I_MUL: r = a * b; return true;
            case I_AND: r = a & b; return true;
            case I_ORR: r = a | b; return true;
            case I_EOR: r = a ^ b; return true;
            case I_BIC: r = a & ~b; return true;
            case I_LSL: r = (b & 0xffu) >= 32u ? 0u : a << (b & 0xffu); return true;
            case I_LSR: r = (b & 0xffu) >= 32u ? 0u : a >> (b & 0xffu); return true;
            case I_ASR: r = static_cast<uint32_t>(static_cast<int32_t>(a) >> std::min<uint32_t>(b & 0xffu, 31u)); return true;
            case I_UDIV: if (!b) return false; r = a / b; return true;
            case I_SDIV:
                if (!b || (a == 0x80000000u && b == 0xffffffffu)) return false;
                r = static_cast<uint32_t>(static_cast<int32_t>(a) / static_cast<int32_t>(b)); return true;
            case I_SMMUL: r = static_cast<uint32_t>((static_cast<int64_t>(static_cast<int32_t>(a)) * static_cast<int32_t>(b)) >> 32); return true;
            case I_UMULH: r = static_cast<uint32_t>((static_cast<uint64_t>(a) * b) >> 32); return true;
            default: return false;
        }
    }
    static uint32_t irShifted(uint32_t v, uint8_t type, uint8_t amount) {
        if (!amount) return v;
        if (type == 0) return v << amount;
        if (type == 1) return v >> amount;
        return static_cast<uint32_t>(static_cast<int32_t>(v) >> amount);
    }
    static bool irCondHolds(uint8_t cc, uint32_t a, uint32_t b) {
        int32_t sa = static_cast<int32_t>(a), sb = static_cast<int32_t>(b);
        switch (cc) {
            case kCcEq: return a == b; case kCcNe: return a != b;
            case kCcHs: return a >= b; case kCcLo: return a < b; case kCcHi: return a > b; case kCcLs: return a <= b;
            case kCcGe: return sa >= sb; case kCcLt: return sa < sb; case kCcGt: return sa > sb; case kCcLe: return sa <= sb;
            default: return true;
        }
    }
    static bool irCommutative(IrOpc op) {
        return op == I_ADD || op == I_MUL || op == I_AND || op == I_ORR || op == I_EOR || op == I_SMMUL || op == I_UMULH;
    }

    struct IrKey {
        uint8_t op, cc, width, shType, shAmt; bool sign, fcmp, tst;
        int a, b, c, e, obj; int64_t imm;
        bool operator==(const IrKey& o) const {
            return op == o.op && cc == o.cc && width == o.width && shType == o.shType && shAmt == o.shAmt && sign == o.sign &&
                   fcmp == o.fcmp && tst == o.tst && a == o.a && b == o.b && c == o.c && e == o.e && obj == o.obj && imm == o.imm;
        }
    };
    struct IrKeyHash {
        size_t operator()(const IrKey& k) const {
            size_t h = k.op * 131u + k.cc * 7u + k.width * 3u + k.shType * 17u + k.shAmt * 29u + k.sign + k.fcmp * 2u;
            for (int64_t v : {int64_t(k.a), int64_t(k.b), int64_t(k.c), int64_t(k.e), int64_t(k.obj), k.imm})
                h = h * 1000003u ^ static_cast<size_t>(v);
            return h;
        }
    };

    // Known high bits of a value: zero-extended from `zeroFrom` bits, or
    // sign-extended from `signFrom` bits (32 = nothing known).
    struct IrBitsKnown { uint8_t zeroFrom = 32, signFrom = 32; };
    IrBitsKnown irKnownOf(const IrInst& i, const std::function<IrBitsKnown(int)>& operand) const {
        IrBitsKnown k;
        switch (i.op) {
            case I_IMM: {
                uint32_t v = static_cast<uint32_t>(i.imm);
                uint8_t z = 32; while (z > 0 && !(v >> (z - 1))) --z; k.zeroFrom = z;
                int32_t sv = static_cast<int32_t>(v);
                uint8_t sbits = 32; while (sbits > 1 && (sv >> (sbits - 2)) == (sv >> 31)) --sbits;
                k.signFrom = sbits;
                return k;
            }
            case I_UXTB: k.zeroFrom = 8; k.signFrom = 9; return k;
            case I_UXTH: k.zeroFrom = 16; k.signFrom = 17; return k;
            case I_SXTB: k.signFrom = 8; return k;
            case I_SXTH: k.signFrom = 16; return k;
            case I_SETCC: k.zeroFrom = 1; k.signFrom = 2; return k;
            case I_CLZ: k.zeroFrom = 6; k.signFrom = 7; return k;
            case I_UBFX: k.zeroFrom = i.width; k.signFrom = static_cast<uint8_t>(std::min(32, i.width + 1)); return k;
            case I_SBFX: k.signFrom = i.width; return k;
            case I_LOAD:
                if (irIsFp(i.d) || i.width == 4) return k;
                if (i.sign) k.signFrom = static_cast<uint8_t>(i.width * 8);
                else { k.zeroFrom = static_cast<uint8_t>(i.width * 8); k.signFrom = static_cast<uint8_t>(i.width * 8 + 1); }
                return k;
            case I_LSR:
                if (i.b < 0 && i.imm > 0 && i.imm < 32) {
                    IrBitsKnown a = operand(i.a);
                    k.zeroFrom = static_cast<uint8_t>(std::max<int>(0, std::min<int>(a.zeroFrom, 32 - static_cast<int>(i.imm))));
                    k.signFrom = static_cast<uint8_t>(std::min(32, k.zeroFrom + 1));
                }
                return k;
            case I_AND: {
                IrBitsKnown a = operand(i.a);
                uint8_t z = a.zeroFrom;
                if (i.b < 0) {
                    uint32_t v = static_cast<uint32_t>(i.imm);
                    uint8_t m = 32; while (m > 0 && !(v >> (m - 1))) --m;
                    z = std::min(z, m);
                } else z = std::min(z, operand(i.b).zeroFrom);
                k.zeroFrom = z; k.signFrom = static_cast<uint8_t>(std::min(32, z + 1));
                return k;
            }
            case I_COPY: return operand(i.a);
            default: return k;
        }
    }

    // Local value numbering, constant folding and copy propagation.
    void irLocalValueNumbering() {
        IrFunction& fn = ir_;
        std::vector<int> defCount(fn.vregs.size(), 0);
        for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; });
        std::unordered_map<int, uint32_t> globalConst;
        for (auto& b : fn.blocks)
            for (auto& i : b.ins)
                if (i.op == I_IMM && i.d >= kFirstVreg && defCount[i.d] == 1) globalConst[i.d] = static_cast<uint32_t>(i.imm);

        std::vector<const IrInst*> singleDef(fn.vregs.size(), nullptr);
        for (auto& b : fn.blocks) for (auto& i : b.ins) if (i.d >= kFirstVreg && defCount[i.d] == 1) singleDef[i.d] = &i;
        // known bits of single-definition values hold everywhere
        std::vector<IrBitsKnown> known(fn.vregs.size());
        {
            std::vector<const IrInst*> def(fn.vregs.size(), nullptr);
            for (auto& b : fn.blocks) for (auto& i : b.ins) if (i.d >= kFirstVreg && defCount[i.d] == 1) def[i.d] = &i;
            std::vector<char> state(fn.vregs.size(), 0);
            std::function<IrBitsKnown(int)> knownOf = [&](int v) -> IrBitsKnown {
                if (v < kFirstVreg || defCount[v] != 1 || !def[v]) return IrBitsKnown{};
                if (state[v] == 2) return known[v];
                if (state[v] == 1) return IrBitsKnown{};
                state[v] = 1;
                known[v] = irKnownOf(*def[v], knownOf);
                state[v] = 2;
                return known[v];
            };
            for (size_t v = kFirstVreg; v < fn.vregs.size(); ++v) knownOf(static_cast<int>(v));
        }
        auto redundantExtension = [&](const IrInst& i) {
            if (i.a < kFirstVreg || defCount[i.a] != 1) return false;
            const IrBitsKnown& k = known[i.a];
            switch (i.op) {
                case I_UXTB: return k.zeroFrom <= 8;
                case I_UXTH: return k.zeroFrom <= 16;
                case I_SXTB: return k.signFrom <= 8 || k.zeroFrom <= 7;
                case I_SXTH: return k.signFrom <= 16 || k.zeroFrom <= 15;
                default: return false;
            }
        };
        // Superlocal: a block with a single predecessor inherits its facts.
        struct LvnState {
            std::unordered_map<int, uint32_t> konst;
            std::unordered_map<int, int> copyOf;
            std::unordered_map<IrKey, int, IrKeyHash> avail;
            std::unordered_map<int, std::vector<IrKey>> keysUsing;
        };
        irBuildCfg();
        std::vector<int> rpo = irReversePostorder();
        std::vector<std::unique_ptr<LvnState>> outState(fn.blocks.size());
        for (int bn : rpo) {
            auto& block = fn.blocks[bn];
            if (!block.reachable) continue;
            LvnState st;
            if (block.pred.size() == 1u && block.pred[0] != bn && outState[block.pred[0]]) st = *outState[block.pred[0]];
            auto& konst = st.konst;
            auto& copyOf = st.copyOf;
            auto& avail = st.avail;
            auto& keysUsing = st.keysUsing;
            auto constOf = [&](int v, uint32_t& value) {
                if (v < kFirstVreg) return false;
                auto k = konst.find(v);
                if (k != konst.end()) { value = k->second; return true; }
                auto g = globalConst.find(v);
                if (g != globalConst.end()) { value = g->second; return true; }
                return false;
            };
            auto resolve = [&](int v) {
                auto c = copyOf.find(v);
                return c == copyOf.end() ? v : c->second;
            };
            auto kill = [&](int v) {
                konst.erase(v);
                copyOf.erase(v);
                for (auto it = copyOf.begin(); it != copyOf.end();) it = it->second == v ? copyOf.erase(it) : std::next(it);
                auto users = keysUsing.find(v);
                if (users != keysUsing.end()) {
                    for (const IrKey& k : users->second) avail.erase(k);
                    keysUsing.erase(users);
                }
            };
            auto killLoads = [&]() {
                for (auto it = avail.begin(); it != avail.end();) it = it->first.op == I_LOAD ? avail.erase(it) : std::next(it);
            };
            // a store only clobbers loads it may overlap
            auto isGlobalBase = [&](int base) { return irGlobalBase(base); };
            auto killAliased = [&](const IrInst& st) {
                for (auto it = avail.begin(); it != avail.end();) {
                    const IrKey& k = it->first;
                    bool keep = false;
                    if (k.op == I_LOAD && k.b < 0 && st.b < 0) {
                        const bool disjoint = k.imm + k.width <= st.imm || st.imm + st.width <= k.imm;
                        if (k.a == st.a && k.obj == st.obj && disjoint) keep = true;
                        else if (k.obj >= 0 && st.obj >= 0 && k.obj != st.obj) keep = true;
                        else if ((k.obj >= 0 && isGlobalBase(st.a)) || (st.obj >= 0 && isGlobalBase(k.a))) keep = true;
                    }
                    it = (k.op == I_LOAD && !keep) ? avail.erase(it) : std::next(it);
                }
            };
            for (IrInst& i : block.ins) {
                if (i.op != I_BFI) irMapUses(i, resolve);
                // immediate operands
                uint32_t ka, kb;
                if (irIsAlu(i.op) && i.b >= 0 && i.shAmt == 0 && constOf(i.b, kb)) { i.b = -1; i.imm = kb; }
                else if (irIsAlu(i.op) && i.b >= 0 && constOf(i.b, kb)) { i.imm = irShifted(kb, i.shType, i.shAmt); i.b = -1; i.shAmt = 0; i.shType = 0; }
                if (irIsAlu(i.op) && i.b >= 0 && i.shAmt == 0 && irCommutative(i.op) && constOf(i.a, ka)) { i.a = i.b; i.b = -1; i.imm = ka; }
                if ((i.op == I_LOAD || i.op == I_STORE) && i.b >= 0 && !i.wb && constOf(i.b, kb)) {
                    i.imm += static_cast<int64_t>(static_cast<int32_t>(kb << i.shAmt));
                    i.b = -1; i.shAmt = 0;
                }
                if ((i.op == I_SETCC || i.op == I_SELECT || i.op == I_CONDBR) && !i.fcmp && !i.tst && i.b >= 0) {
                    if (constOf(i.b, kb)) { i.b = -1; i.imm = kb; }
                    else if (constOf(i.a, ka)) { i.a = i.b; i.b = -1; i.imm = ka; i.cc = irSwapCond(i.cc); }
                }
                // folding
                if (irIsAlu(i.op) && i.b < 0 && constOf(i.a, ka)) {
                    uint32_t r;
                    if (irFold(i.op, ka, static_cast<uint32_t>(i.imm), r)) { int d = i.d; i = IrInst{}; i.op = I_IMM; i.d = d; i.imm = r; }
                }
                if ((i.op == I_TOF || i.op == I_FROMF) && i.a >= kFirstVreg && defCount[i.a] == 1 && singleDef[i.a] &&
                    singleDef[i.a]->op == (i.op == I_TOF ? I_FROMF : I_TOF) && singleDef[i.a]->a >= kFirstVreg &&
                    defCount[singleDef[i.a]->a] == 1) {
                    int dd = i.d, src = singleDef[i.a]->a; i = IrInst{}; i.op = I_COPY; i.d = dd; i.a = src;
                }
                if ((i.op == I_UXTB || i.op == I_UXTH || i.op == I_SXTB || i.op == I_SXTH) && redundantExtension(i)) {
                    int d = i.d, a = i.a; i = IrInst{}; i.op = I_COPY; i.d = d; i.a = a;
                }
                if (irIsUnary(i.op) && constOf(i.a, ka) && !irIsFp(i.d)) {
                    bool ok = true; uint32_t r = 0;
                    switch (i.op) {
                        case I_NEG: r = 0u - ka; break; case I_MVN: r = ~ka; break;
                        case I_SXTB: r = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(ka))); break;
                        case I_SXTH: r = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(ka))); break;
                        case I_UXTB: r = ka & 0xffu; break; case I_UXTH: r = ka & 0xffffu; break;
                        default: ok = false;
                    }
                    if (ok) { int d = i.d; i = IrInst{}; i.op = I_IMM; i.d = d; i.imm = r; }
                }
                if (i.op == I_SETCC && !i.fcmp && !i.tst && i.b < 0 && constOf(i.a, ka)) {
                    int d = i.d; bool v = irCondHolds(i.cc, ka, static_cast<uint32_t>(i.imm));
                    i = IrInst{}; i.op = I_IMM; i.d = d; i.imm = v;
                }
                if (i.op == I_SELECT && !i.fcmp && !i.tst && i.b < 0 && constOf(i.a, ka)) {
                    int d = i.d, src = irCondHolds(i.cc, ka, static_cast<uint32_t>(i.imm)) ? i.c : i.e;
                    i = IrInst{}; i.op = I_COPY; i.d = d; i.a = src;
                }
                if (i.op == I_CONDBR && !i.fcmp && !i.tst && i.b < 0 && constOf(i.a, ka)) {
                    int target = irCondHolds(i.cc, ka, static_cast<uint32_t>(i.imm)) ? i.t1 : i.t2;
                    i = IrInst{}; i.op = I_BR; i.t1 = target;
                }
                // algebraic identities
                if (irIsAlu(i.op) && i.b < 0) {
                    const uint32_t k = static_cast<uint32_t>(i.imm);
                    bool identity = (k == 0u && (i.op == I_ADD || i.op == I_SUB || i.op == I_ORR || i.op == I_EOR ||
                                                 i.op == I_LSL || i.op == I_LSR || i.op == I_ASR || i.op == I_BIC)) ||
                                    (k == 1u && (i.op == I_MUL || i.op == I_UDIV || i.op == I_SDIV)) ||
                                    (k == 0xffffffffu && i.op == I_AND);
                    if (identity) { int d = i.d, a = i.a; i = IrInst{}; i.op = I_COPY; i.d = d; i.a = a; }
                    else if (k == 0u && (i.op == I_AND || i.op == I_MUL)) { int d = i.d; i = IrInst{}; i.op = I_IMM; i.d = d; i.imm = 0; }
                }
                if (i.op == I_COPY && i.a >= 0 && i.d >= kFirstVreg) {
                    uint32_t k;
                    if (!irIsFp(i.d) && constOf(i.a, k)) { int d = i.d; i = IrInst{}; i.op = I_IMM; i.d = d; i.imm = k; }
                }
                // common subexpressions
                bool candidate = irPure(i) && i.op != I_COPY && i.op != I_BFI && i.op != I_IMM && i.op != I_FIMM && i.d >= kFirstVreg;
                IrKey key{};
                if (candidate) {
                    key = IrKey{static_cast<uint8_t>(i.op), i.cc, i.width, i.shType, i.shAmt, i.sign,
                                i.op == I_LOAD ? irIsFp(i.d) : i.fcmp, i.tst, i.a, i.b, i.c, i.e, i.obj, i.imm};
                    auto found = avail.find(key);
                    if (found != avail.end()) { int d = i.d, src = found->second; i = IrInst{}; i.op = I_COPY; i.d = d; i.a = src; candidate = false; }
                }
                if (i.op == I_STORE && !i.vol && !i.wb) killAliased(i);
                else if (i.op == I_STORE || i.op == I_CALL || i.op == I_LEGACY || (i.op == I_LOAD && i.vol)) killLoads();
                if (i.op == I_STORE && !i.vol && !i.wb && i.c >= kFirstVreg) {
                    // the stored value is what a matching load would read
                    auto forward = [&](bool sign) {
                        IrKey k{static_cast<uint8_t>(I_LOAD), i.cc, i.width, i.shType, i.shAmt, sign, irIsFp(i.c), false,
                                i.a, i.b, -1, -1, i.obj, i.imm};
                        avail[k] = i.c;
                        for (int v : {k.a, k.b, i.c}) if (v >= 0) keysUsing[v].push_back(k);
                    };
                    const IrBitsKnown kb2 = defCount[i.c] == 1 ? known[i.c] : IrBitsKnown{};
                    if (i.width == 4) forward(false);
                    else {
                        if (kb2.zeroFrom <= i.width * 8) forward(false);
                        if (kb2.signFrom <= i.width * 8) forward(true);
                    }
                }
                if (i.op == I_CALL || i.op == I_LEGACY) {
                    for (auto it = avail.begin(); it != avail.end();) {
                        const IrKey& k = it->first;
                        bool phys = (k.a >= 0 && k.a < kFirstVreg && irTracked(k.a)) || (k.b >= 0 && k.b < kFirstVreg && irTracked(k.b));
                        it = phys ? avail.erase(it) : std::next(it);
                    }
                }
                irForDefs(i, [&](int v) { kill(v); });
                if (i.op == I_IMM && i.d >= kFirstVreg) konst[i.d] = static_cast<uint32_t>(i.imm);
                if (i.op == I_COPY && i.d >= kFirstVreg && i.a >= kFirstVreg && i.d != i.a) copyOf[i.d] = i.a;
                if (candidate && i.d >= 0) {
                    bool selfReference = key.a == i.d || key.b == i.d || key.c == i.d || key.e == i.d;
                    if (!selfReference) {
                        avail[key] = i.d;
                        for (int v : {key.a, key.b, key.c, key.e}) if (v >= 0) keysUsing[v].push_back(key);
                        keysUsing[i.d].push_back(key);
                    }
                }
            }
            outState[bn] = std::make_unique<LvnState>(std::move(st));
        }
        irBuildCfg();
    }

    std::vector<int> irReversePostorder() {
        const size_t nb = ir_.blocks.size();
        std::vector<char> seen(nb, 0);
        std::vector<int> post;
        std::vector<std::pair<int, size_t>> stack{{0, 0}};
        seen[0] = 1;
        while (!stack.empty()) {
            auto& top = stack.back();
            const auto& succ = ir_.blocks[top.first].succ;
            if (top.second < succ.size()) {
                int s = succ[top.second++];
                if (!seen[s]) { seen[s] = 1; stack.push_back({s, 0}); }
            } else { post.push_back(top.first); stack.pop_back(); }
        }
        std::reverse(post.begin(), post.end());
        return post;
    }



    // ---------------------------------------------------------------- global scalar promotion
    // A global scalar accessed at a fixed address inside a call-free loop,
    // where no other access in the loop can overlap it, lives in a register
    // for the loop: loaded in the preheader and stored back on every exit.
    struct IrObjectRange { int base = -1; int64_t lo = 0, hi = 0; bool known = false; };

    // The global object a pointer value is derived from (C pointer arithmetic
    // stays inside its object).
    IrObjectRange irPointerObject(int v, const std::vector<const IrInst*>& def, const std::vector<int>& defCount, int depth = 0) {
        IrObjectRange r;
        // the safepoint control-word pointer addresses firmware memory only
        if (v >= kFirstVreg && v == ir_.pollPointer) { r.base = -2; r.known = true; return r; }
        if (v < kFirstVreg || depth > 8 || defCount[v] != 1 || !def[v]) return r;
        const IrInst& i = *def[v];
        if (i.op == I_ADD && i.b < 0 && irGlobalBase(i.a)) {
            const int64_t off = static_cast<int64_t>(static_cast<uint32_t>(i.imm));
            for (const Global& g : program_.globals) {
                if (isRxPlacement(g.placement) || spaceRegister(g.space) != i.a) continue;
                const int64_t lo = g.arenaOffset, hi = lo + g.type.objectBytes();
                if (off >= lo && off < hi) { r.base = i.a; r.lo = lo; r.hi = hi; r.known = true; return r; }
            }
            return r;
        }
        if (i.op == I_COPY) return irPointerObject(i.a, def, defCount, depth + 1);
        if ((i.op == I_ADD || i.op == I_SUB) && i.a >= kFirstVreg) {
            IrObjectRange a = irPointerObject(i.a, def, defCount, depth + 1);
            if (a.known) return a;
            if (i.op == I_ADD && i.b >= 0 && i.shAmt == 0) return irPointerObject(i.b, def, defCount, depth + 1);
        }
        return r;
    }

    void irPromoteGlobals() {
        IrFunction& fn = ir_;
        for (int round = 0; round < 64; ++round) {
        irBuildCfg();
        irFindLoops();
        if (irLoops_.empty()) return;
        const auto loops = irLoops_;
        bool did = false;
        for (const std::vector<int>& body : loops) {
            if (did) break;
            std::set<int> inLoop(body.begin(), body.end());
            const int pre = irPreheader(body[0], inLoop);
            if (pre < 0) continue;
            std::vector<int> defCount(fn.vregs.size(), 0);
            std::vector<const IrInst*> def(fn.vregs.size(), nullptr);
            for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; def[v] = &i; });
            bool calls = false;
            struct Loc { int base; int64_t off; uint8_t width; bool fp; };
            std::vector<Loc> candidates;
            for (int n : body)
                for (const IrInst& i : fn.blocks[n].ins) {
                    if (i.op == I_CALL || i.op == I_LEGACY) calls = true;
                    if ((i.op == I_LOAD || i.op == I_STORE) && irGlobalBase(i.a) && i.b < 0 && i.obj < 0 && !i.wb &&
                        i.width == 4 && !i.vol) {
                        const bool fp = irIsFp(i.op == I_LOAD ? i.d : i.c);
                        bool seen = false;
                        for (const Loc& l : candidates) if (l.base == i.a && l.off == i.imm) seen = true;
                        if (!seen) candidates.push_back({i.a, i.imm, 4, fp});
                    }
                }
            if (calls || candidates.empty()) continue;
            for (const Loc& loc : candidates) {
                if (did) break;
                bool ok = true, stored = false;
                for (int n : body) {
                    for (const IrInst& i : fn.blocks[n].ins) {
                        if (i.op != I_LOAD && i.op != I_STORE) continue;
                        const bool same = i.a == loc.base && i.b < 0 && i.obj < 0 && i.imm == loc.off && !i.wb;
                        if (same) {
                            if (i.vol || i.width != 4 || irIsFp(i.op == I_LOAD ? i.d : i.c) != loc.fp) ok = false;
                            if (i.op == I_STORE) stored = true;
                            continue;
                        }
                        // must not overlap [off, off + 4)
                        if (i.obj >= 0 && i.a == kPSP) continue;                 // frame object
                        if (i.a == kPSP) continue;                                // outgoing arguments
                        if (irGlobalBase(i.a) && i.b < 0 && !i.wb) {
                            if (i.a != loc.base || i.imm + i.width <= loc.off || loc.off + 4 <= i.imm) continue;
                            ok = false; continue;
                        }
                        IrObjectRange o = irPointerObject(i.a, def, defCount);
                        if (o.known && (o.base != loc.base || loc.off + 4 <= o.lo || o.hi <= loc.off)) continue;
                        ok = false;
                    }
                    if (!ok) break;
                }
                if (!ok) continue;
                // exits: every edge from the loop to outside
                std::vector<std::pair<int, int>> exits;
                for (int n : body) for (int s : fn.blocks[n].succ) if (!inLoop.count(s)) exits.push_back({n, s});
                const int v = irNewVreg(loc.fp);
                IrInst load; load.op = I_LOAD; load.d = v; load.a = loc.base; load.imm = loc.off; load.width = 4;
                auto& preIns = fn.blocks[pre].ins;
                preIns.insert(preIns.end() - 1, load);
                for (int n : body)
                    for (IrInst& i : fn.blocks[n].ins) {
                        const bool same = (i.op == I_LOAD || i.op == I_STORE) && i.a == loc.base && i.b < 0 && i.obj < 0 && i.imm == loc.off && !i.wb;
                        if (!same) continue;
                        if (i.op == I_LOAD) { int dst = i.d; i = IrInst{}; i.op = I_COPY; i.d = dst; i.a = v; }
                        else { int src = i.c; i = IrInst{}; i.op = I_COPY; i.d = v; i.a = src; }
                    }
                if (stored) {
                    for (auto [from, to] : exits) {
                        // split the edge with a block that writes the value back
                        int e = static_cast<int>(fn.blocks.size());
                        fn.blocks.emplace_back();
                        IrInst st; st.op = I_STORE; st.a = loc.base; st.imm = loc.off; st.c = v; st.width = 4;
                        IrInst br; br.op = I_BR; br.t1 = to;
                        fn.blocks[e].ins = {st, br};
                        IrInst& t = fn.blocks[from].ins.back();
                        if (t.op == I_BR && t.t1 == to) t.t1 = e;
                        else if (t.op == I_CONDBR) { if (t.t1 == to) t.t1 = e; if (t.t2 == to) t.t2 = e; }
                        else if (t.op == I_SWITCH) { if (t.t2 == to) t.t2 = e; for (int& x : t.table) if (x == to) x = e; }
                    }
                }
                irBuildCfg();
                did = true;
            }
        }
        if (!did) break;
        }
        irBuildCfg();
    }

    // ---------------------------------------------------------------- dominators
    std::vector<int> irIdom_;
    void irDominators() {
        const int nb = static_cast<int>(ir_.blocks.size());
        std::vector<int> rpo = irReversePostorder();
        std::vector<int> index(nb, -1);
        for (size_t k = 0; k < rpo.size(); ++k) index[rpo[k]] = static_cast<int>(k);
        irIdom_.assign(nb, -1);
        irIdom_[0] = 0;
        auto intersect = [&](int a, int b) {
            while (a != b) {
                while (index[a] > index[b]) a = irIdom_[a];
                while (index[b] > index[a]) b = irIdom_[b];
            }
            return a;
        };
        bool changed = true;
        while (changed) {
            changed = false;
            for (int b : rpo) {
                if (b == 0) continue;
                int idom = -1;
                for (int p : ir_.blocks[b].pred) {
                    if (index[p] < 0 || irIdom_[p] < 0) continue;
                    idom = idom < 0 ? p : intersect(p, idom);
                }
                if (idom >= 0 && irIdom_[b] != idom) { irIdom_[b] = idom; changed = true; }
            }
        }
    }
    bool irDominates(int a, int b) const {
        for (int guard = 0; guard < 100000; ++guard) {
            if (a == b) return true;
            if (b < 0 || b == 0 || irIdom_[b] < 0 || irIdom_[b] == b) return a == b;
            b = irIdom_[b];
        }
        return false;
    }

    // ---------------------------------------------------------------- induction variables
    // For a counter i stepped once per iteration, array accesses B[i] become a
    // pointer induction variable p = B + (i << s).  When i then only feeds
    // the exit test, the test compares pointers (or counts down to zero) and
    // the counter disappears.
    void irStrengthReduce() {
        IrFunction& fn = ir_;
        std::set<int> done;
        for (int attempt = 0; attempt < 32; ++attempt) {
            irBuildCfg();
            irFindLoops();
            if (irLoops_.empty()) return;
            irDominators();
            irLiveness();
            std::vector<int> defCount(fn.vregs.size(), 0);
            for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; });
            bool transformed = false;
            for (const std::vector<int>& body : irLoops_) {
                if (transformed) break;
                std::set<int> inLoop(body.begin(), body.end());
                const int header = body[0];
                const int pre = irPreheader(header, inLoop);
                if (pre < 0) continue;
                std::vector<int> latches;
                for (int p : fn.blocks[header].pred) if (inLoop.count(p)) latches.push_back(p);
                if (latches.size() != 1u) continue;
                const int latch = latches[0];
                std::set<int> definedInLoop;
                for (int n : body) for (auto& i : fn.blocks[n].ins) irForDefs(i, [&](int v) { definedInLoop.insert(v); });
                auto invariant = [&](int v) { return v >= 0 && (!irTracked(v) || !definedInLoop.count(v)) && v != kPSP; };
                for (int n : body) {
                    if (transformed) break;
                    if (!irDominates(n, latch)) continue;
                    for (size_t k = 0; k < fn.blocks[n].ins.size() && !transformed; ++k) {
                        const IrInst inc = fn.blocks[n].ins[k];
                        if ((inc.op != I_ADD && inc.op != I_SUB) || inc.b >= 0 || inc.d != inc.a || inc.d < kFirstVreg ||
                            irIsFp(inc.d) || defCount[inc.d] != 2 || done.count(inc.d)) continue;
                        const int iv = inc.d;
                        const int64_t step = inc.op == I_ADD ? static_cast<int32_t>(static_cast<uint32_t>(inc.imm))
                                                            : -static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(inc.imm)));
                        done.insert(iv);
                        transformed = irReduceInduction(body, inLoop, pre, latch, n, static_cast<int>(k), iv, step, invariant, defCount);
                    }
                }
            }
            if (!transformed) break;
        }
        irBuildCfg();
    }

    template <typename Inv>
    bool irReduceInduction(const std::vector<int>& body, const std::set<int>& inLoop, int pre, int latch,
                           int incBlock, int incIndex, int iv, int64_t step, Inv invariant, const std::vector<int>& defCount) {
        IrFunction& fn = ir_;
        struct MemUse { int block, index; int64_t offset; };
        struct Group { int base; int64_t scale; std::vector<MemUse> mems; std::vector<MemUse> addrs; bool dominating = false; };
        std::vector<Group> groups;
        auto groupOf = [&](int base, int64_t scale) -> Group& {
            for (Group& g : groups) if (g.base == base && g.scale == scale) return g;
            groups.push_back(Group{base, scale, {}, {}, false});
            return groups.back();
        };
        // affine forms value = m * iv + a of single-definition temps derived from iv
        struct Affine { int64_t m, a; };
        std::unordered_map<int, Affine> affine;
        affine[iv] = {1, 0};
        auto aff = [&](int v, Affine& out) {
            auto it = affine.find(v);
            if (it == affine.end()) return false;
            out = it->second; return true;
        };
        std::vector<int> ordered;
        for (int n : irReversePostorder()) if (inLoop.count(n)) ordered.push_back(n);
        for (int n : ordered) {
            for (const IrInst& i : fn.blocks[n].ins) {
                if (i.d < kFirstVreg || i.d == iv || defCount[i.d] != 1 || irIsFp(i.d)) continue;
                Affine x{}, y{}, r{};
                bool ok = false;
                const int64_t k = static_cast<int32_t>(static_cast<uint32_t>(i.imm));
                if (i.op == I_MUL && i.b < 0 && aff(i.a, x)) { r = {x.m * k, x.a * k}; ok = true; }
                else if (i.op == I_LSL && i.b < 0 && i.imm > 0 && i.imm < 24 && aff(i.a, x)) { r = {x.m << i.imm, x.a << i.imm}; ok = true; }
                else if (i.op == I_ADD && i.b < 0 && aff(i.a, x)) { r = {x.m, x.a + k}; ok = true; }
                else if (i.op == I_SUB && i.b < 0 && aff(i.a, x)) { r = {x.m, x.a - k}; ok = true; }
                else if ((i.op == I_ADD || i.op == I_SUB || i.op == I_RSB) && i.b >= 0 && i.shType == 0 && i.shAmt < 24 &&
                         aff(i.a, x) && aff(i.b, y)) {
                    y = {y.m << i.shAmt, y.a << i.shAmt};
                    if (i.op == I_ADD) r = {x.m + y.m, x.a + y.a};
                    else if (i.op == I_SUB) r = {x.m - y.m, x.a - y.a};
                    else r = {y.m - x.m, y.a - x.a};
                    ok = true;
                }
                if (ok && std::llabs(r.m) < (int64_t(1) << 24) && std::llabs(r.a) < (int64_t(1) << 30))
                    affine[i.d] = r;
            }
        }
        // addresses B + (m*iv + a) << s with B invariant
        for (int n : body) {
            auto& ins = fn.blocks[n].ins;
            for (size_t k = 0; k < ins.size(); ++k) {
                const IrInst& i = ins[k];
                Affine f{};
                if ((i.op == I_LOAD || i.op == I_STORE) && i.wb == 0 && i.obj < 0 && i.b >= 0 && i.shType == 0 &&
                    invariant(i.a) && aff(i.b, f) && f.m != 0) {
                    Group& g = groupOf(i.a, f.m << i.shAmt);
                    g.mems.push_back({n, static_cast<int>(k), (f.a << i.shAmt) + i.imm});
                    if (irDominates(n, latch)) g.dominating = true;
                    continue;
                }
                if (i.op == I_ADD && i.b >= 0 && i.shType == 0 && i.a != i.b && i.d >= kFirstVreg && !affine.count(i.d)) {
                    if (invariant(i.a) && aff(i.b, f) && f.m != 0) {
                        groupOf(i.a, f.m << i.shAmt).addrs.push_back({n, static_cast<int>(k), f.a << i.shAmt});
                        continue;
                    }
                    if (i.shAmt == 0 && invariant(i.b) && aff(i.a, f) && f.m != 0) {
                        groupOf(i.b, f.m).addrs.push_back({n, static_cast<int>(k), f.a});
                        continue;
                    }
                }
            }
        }
        // the exit test
        int compareBlock = -1, compareIndex = -1;
        {
            auto& ins = fn.blocks[latch].ins;
            if (!ins.empty()) {
                const IrInst& t = ins.back();
                if (t.op == I_CONDBR && t.a == iv && !t.fcmp && !t.tst && (t.b < 0 || invariant(t.b))) {
                    compareBlock = latch; compareIndex = static_cast<int>(ins.size()) - 1;
                }
            }
        }
        while (groups.size() > 3u) groups.pop_back();
        // live after the loop?  Values computed from iv count too: an early
        // exit that still reads B[i*k + c] needs the counter's real value, so
        // its increment must stay (the exit test is then left alone).
        bool liveOut = false;
        for (int n : body)
            for (int s : fn.blocks[n].succ) {
                if (inLoop.count(s)) continue;
                if (irLiveIn_[s].get(iv)) liveOut = true;
                for (const auto& derived : affine)
                    if (irLiveIn_[s].get(derived.first)) liveOut = true;
            }
        auto insertPre = [&](const IrInst& x) {
            auto& t = fn.blocks[pre].ins;
            t.insert(t.end() - 1, x);
        };
        std::vector<std::pair<int, IrInst>> afterInc;   // inserted right after the increment
        bool changed = false;
        int lftrPointer = -1; int lftrBase = -1; uint32_t lftrScale = 1;
        // base + x * K into a fresh vreg in the preheader
        auto scaledSum = [&](int base, int x, int64_t xImm, uint32_t k) {
            int dst = irNewVreg();
            const bool pow2 = k && !(k & (k - 1u));
            uint8_t s = 0; while (pow2 && (1u << s) != k) ++s;
            IrInst a; a.op = I_ADD; a.d = dst; a.a = base;
            if (x < 0) a.imm = static_cast<uint32_t>(static_cast<uint64_t>(xImm) * k);
            else if (pow2 && s <= 31) { a.b = x; a.shAmt = s; }
            else {
                IrInst m; m.op = I_MUL; m.d = irNewVreg(); m.a = x; m.b = -1; m.imm = k;
                insertPre(m);
                a.b = m.d;
            }
            insertPre(a);
            return dst;
        };
        for (Group& g : groups) {
            if (g.mems.empty() && g.addrs.empty()) continue;
            int p = scaledSum(g.base, iv, 0, static_cast<uint32_t>(g.scale));
            IrInst bump; bump.d = p; bump.a = p;
            int64_t delta = step * g.scale;
            if (delta < -4095 || delta > 4095) {
                IrInst k; k.op = I_IMM; k.d = irNewVreg(); k.imm = static_cast<uint32_t>(delta);
                insertPre(k);
                bump.op = I_ADD; bump.b = k.d;
            } else { bump.op = delta >= 0 ? I_ADD : I_SUB; bump.imm = static_cast<uint32_t>(delta >= 0 ? delta : -delta); }
            afterInc.push_back({0, bump});
            for (const MemUse& m : g.mems) {
                IrInst& x = fn.blocks[m.block].ins[m.index];
                x.a = p; x.b = -1; x.shAmt = 0; x.imm = m.offset;
            }
            for (const MemUse& m : g.addrs) {
                IrInst& x = fn.blocks[m.block].ins[m.index];
                int dst = x.d; x = IrInst{};
                if (m.offset) { x.op = I_ADD; x.d = dst; x.a = p; x.imm = static_cast<uint32_t>(m.offset); }
                else { x.op = I_COPY; x.d = dst; x.a = p; }
            }
            if (g.dominating && lftrPointer < 0 && !g.mems.empty() && g.scale > 0) {
                lftrPointer = p; lftrBase = g.base; lftrScale = static_cast<uint32_t>(g.scale);
            }
            changed = true;
        }
        // does anything but the increment and the exit test still need iv?
        bool otherUse = false;
        {
            std::set<int> needed;
            for (int bn : body) {
                const auto& b = fn.blocks[bn];
                for (size_t k = 0; k < b.ins.size(); ++k) {
                    const IrInst& x = b.ins[k];
                    if (bn == incBlock && static_cast<int>(k) == incIndex) continue;
                    if (bn == compareBlock && static_cast<int>(k) == compareIndex) continue;
                    if (x.d >= 0 && affine.count(x.d) && x.d != iv) continue;  // chain definitions
                    irForUses(x, [&](int v) { if (affine.count(v)) needed.insert(v); });
                }
            }
            bool grew = true;
            while (grew) {
                grew = false;
                for (int bn : body)
                    for (const IrInst& x : fn.blocks[bn].ins)
                        if (x.d >= 0 && x.d != iv && affine.count(x.d) && needed.count(x.d))
                            irForUses(x, [&](int v) { if (affine.count(v) && needed.insert(v).second) grew = true; });
            }
            otherUse = needed.count(iv) != 0;
        }
        // exit test replacement
        bool removeIncrement = false;
        if (!otherUse && !liveOut && compareBlock >= 0 &&
            inLoop.count(fn.blocks[compareBlock].ins[compareIndex].t1) && !inLoop.count(fn.blocks[compareBlock].ins[compareIndex].t2)) {
            IrInst& cmp = fn.blocks[compareBlock].ins[compareIndex];
            const uint8_t cc = cmp.cc;
            // the loop is entered only when the test holds: a matching guard, or a constant start
            bool guarded = false;
            if (fn.blocks[pre].pred.size() == 1u) {
                const IrInst& g = fn.blocks[fn.blocks[pre].pred[0]].ins.back();
                if (g.op == I_CONDBR && g.t1 == pre && g.cc == cc && g.a == iv && g.b == cmp.b && g.imm == cmp.imm && !g.tst && !g.fcmp)
                    guarded = true;
            }
            if (!guarded && cmp.b < 0) {
                for (auto& b : fn.blocks) {
                    if (!b.reachable) continue;
                    for (auto& x : b.ins)
                        if (x.d == iv && x.op == I_IMM && !inLoop.count(static_cast<int>(&b - &fn.blocks[0])))
                            guarded = irCondHolds(cc, static_cast<uint32_t>(x.imm), static_cast<uint32_t>(cmp.imm));
                }
            }
            const bool upward = step > 0;
            if (lftrPointer >= 0 && upward && (cc == kCcLt || cc == kCcLe || cc == kCcLo || cc == kCcLs || cc == kCcNe)) {
                int lim = cmp.b < 0 ? scaledSum(lftrBase, -1, static_cast<int64_t>(static_cast<uint32_t>(cmp.imm)), lftrScale)
                                    : scaledSum(lftrBase, cmp.b, 0, lftrScale);
                cmp.a = lftrPointer; cmp.b = lim; cmp.imm = 0;
                cmp.cc = cc == kCcLt || cc == kCcLo ? kCcLo : cc == kCcNe ? kCcNe : kCcLs;
                changed = true; removeIncrement = true;
            } else if (lftrPointer < 0 && groups.empty() && step == 1 && guarded && (cc == kCcLt || cc == kCcLo || cc == kCcNe || cc == kCcLe || cc == kCcLs)) {
                // count down: j = N - i (+1 for <=) at entry, j -= 1, loop while j != 0
                int j = irNewVreg();
                IrInst init; init.d = j;
                if (cmp.b < 0) { init.op = I_RSB; init.a = iv; init.imm = static_cast<uint32_t>(cmp.imm); }
                else { init.op = I_SUB; init.a = cmp.b; init.b = iv; }
                insertPre(init);
                if (cc == kCcLe || cc == kCcLs) { IrInst one; one.op = I_ADD; one.d = j; one.a = j; one.imm = 1; insertPre(one); }
                IrInst dec; dec.op = I_SUB; dec.d = j; dec.a = j; dec.imm = 1;
                afterInc.push_back({0, dec});
                cmp.a = j; cmp.b = -1; cmp.imm = 0; cmp.cc = kCcNe;
                changed = true; removeIncrement = true;
            }
        }
        if (!changed) return false;
        auto& incIns = fn.blocks[incBlock].ins;
        std::vector<IrInst> extra;
        for (auto& a : afterInc) extra.push_back(a.second);
        incIns.insert(incIns.begin() + incIndex + 1, extra.begin(), extra.end());
        if (removeIncrement) incIns[incIndex].op = I_NOP;
        for (auto& b : fn.blocks)
            b.ins.erase(std::remove_if(b.ins.begin(), b.ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), b.ins.end());
        return true;
    }

    // ---------------------------------------------------------------- if-conversion
    // Small triangles and diamonds that assign one core variable become
    // speculative computation plus a conditional select (IT + MOV).
    bool irSpeculatable(const IrInst& i) const {
        if (!irPure(i) || i.op == I_LOAD || i.op == I_SDIV || i.op == I_UDIV || i.op == I_BFI) return false;
        if (i.d < 0 || irIsFp(i.d)) return false;
        return true;
    }

    void irIfConvert() {
        IrFunction& fn = ir_;
        for (int round = 0; round < 64; ++round) {
            irBuildCfg();
            irLiveness();
            std::vector<int> defCount(fn.vregs.size(), 0);
            for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; });
            bool changed = false;
            for (size_t hn = 0; hn < fn.blocks.size() && !changed; ++hn) {
                auto& h = fn.blocks[hn];
                if (!h.reachable || h.ins.empty() || h.ins.back().op != I_CONDBR) continue;
                IrInst br = h.ins.back();
                if (br.fcmp) continue;
                auto arm = [&](int n, int& join, int& var, std::vector<IrInst>& body) {
                    const auto& b = fn.blocks[n];
                    if (n == static_cast<int>(hn) || n == 0 || b.pred.size() != 1u || b.ins.empty() || b.ins.back().op != I_BR) return false;
                    if (b.ins.size() < 2u || b.ins.size() > 4u) return false;
                    join = b.ins.back().t1;
                    body.assign(b.ins.begin(), b.ins.end() - 1);
                    for (size_t k = 0; k < body.size(); ++k) {
                        if (!irSpeculatable(body[k])) return false;
                        if (k + 1 < body.size()) {
                            int t = body[k].d;
                            if (t < kFirstVreg || defCount[t] != 1 || irLiveOut_[n].get(t)) return false;
                        }
                    }
                    var = body.back().d;
                    return var >= kFirstVreg;
                };
                int joinT = -1, varT = -1, joinF = -1, varF = -1;
                std::vector<IrInst> bodyT, bodyF;
                const bool okT = arm(br.t1, joinT, varT, bodyT);
                const bool okF = arm(br.t2, joinF, varF, bodyF);
                std::vector<IrInst> hoisted;
                IrInst sel; sel.op = I_SELECT; sel.a = br.a; sel.b = br.b; sel.imm = br.imm; sel.cc = br.cc;
                sel.tst = br.tst; sel.shType = br.shType; sel.shAmt = br.shAmt;
                int join = -1;
                auto rename = [&](std::vector<IrInst>& body) {
                    int t = irNewVreg();
                    body.back().d = t;
                    hoisted.insert(hoisted.end(), body.begin(), body.end());
                    return t;
                };
                if (okT && okF && joinT == joinF && varT == varF) {
                    sel.d = varT; sel.c = rename(bodyT); sel.e = rename(bodyF); join = joinT;
                } else if (okT && joinT == br.t2) {
                    sel.d = varT; sel.c = rename(bodyT); sel.e = varT; join = br.t2;
                } else if (okF && joinF == br.t1) {
                    sel.d = varF; sel.c = varF; sel.e = rename(bodyF); join = br.t1;
                } else continue;
                bool clobbers = false;
                for (const IrInst& x : hoisted) if (x.d == br.a || (br.b >= 0 && x.d == br.b)) clobbers = true;
                if (clobbers) continue;
                h.ins.pop_back();
                h.ins.insert(h.ins.end(), hoisted.begin(), hoisted.end());
                h.ins.push_back(sel);
                IrInst jump; jump.op = I_BR; jump.t1 = join;
                h.ins.push_back(jump);
                changed = true;
            }
            if (!changed) break;
        }
        irBuildCfg();
    }

    // ---------------------------------------------------------------- writeback addressing
    // t = p; p += c; ... [t]   and   [p]; ...; p += c   become post-indexed,
    // p += c; ...; [p]  becomes pre-indexed, when nothing else touches p between.
    void irWriteback() {
        IrFunction& fn = ir_;
        std::vector<int> uses(fn.vregs.size(), 0), defCount(fn.vregs.size(), 0);
        for (auto& b : fn.blocks)
            for (auto& i : b.ins) { irForUses(i, [&](int v) { ++uses[v]; }); irForDefs(i, [&](int v) { ++defCount[v]; }); }
        auto touches = [&](const IrInst& x, int v) {
            bool hit = false;
            irForUses(x, [&](int u) { if (u == v) hit = true; });
            irForDefs(x, [&](int u) { if (u == v) hit = true; });
            return hit;
        };
        auto candidate = [&](const IrInst& m) {
            return (m.op == I_LOAD || m.op == I_STORE) && m.wb == 0 && m.obj < 0 && m.b < 0 && !m.vol && m.imm == 0 &&
                   m.a >= kFirstVreg;
        };
        auto isStep = [&](const IrInst& x, int p, int64_t& c) {
            if ((x.op != I_ADD && x.op != I_SUB) || x.b >= 0 || x.d != p || x.a != p) return false;
            int64_t k = static_cast<int32_t>(static_cast<uint32_t>(x.imm));
            c = x.op == I_ADD ? k : -k;
            return c >= -255 && c <= 255 && c != 0;
        };
        // VLDM/VSTM give binary32 accesses a post-increment of exactly 4
        auto fpAccess = [&](const IrInst& m) { return irIsFp(m.op == I_LOAD ? m.d : m.c); };
        auto clash = [&](const IrInst& m, int p) { return (m.op == I_STORE && m.c == p) || (m.op == I_LOAD && m.d == p); };
        for (auto& block : fn.blocks) {
            auto& ins = block.ins;
            for (size_t k = 0; k < ins.size(); ++k) {
                IrInst& m = ins[k];
                if (!candidate(m)) continue;
                const int base = m.a;
                // pattern 1: t = COPY p ... p = p + c ... [t]
                if (defCount[base] == 1 && uses[base] == 1) {
                    int copyAt = -1;
                    for (size_t j = k; j-- > 0;) if (ins[j].op == I_COPY && ins[j].d == base) { copyAt = static_cast<int>(j); break; }
                    if (copyAt >= 0 && ins[copyAt].a >= kFirstVreg) {
                        const int p = ins[copyAt].a;
                        int stepAt = -1; int64_t c = 0; bool clean = true;
                        for (size_t j = copyAt + 1; j < k; ++j) {
                            if (stepAt < 0 && isStep(ins[j], p, c)) { stepAt = static_cast<int>(j); continue; }
                            if (touches(ins[j], p)) { clean = false; break; }
                        }
                        if (clean && stepAt >= 0 && !clash(m, p) && (!fpAccess(m) || c == 4)) {
                            m.a = p; m.wb = 1; m.imm = c;
                            ins[copyAt].op = I_NOP; ins[stepAt].op = I_NOP;
                            continue;
                        }
                    }
                }
                if (clash(m, base)) continue;
                // pattern 2: [p] ... p = p + c
                {
                    int64_t c = 0;
                    for (size_t j = k + 1; j < ins.size(); ++j) {
                        if (isStep(ins[j], base, c)) { if (!fpAccess(m) || c == 4) { m.wb = 1; m.imm = c; ins[j].op = I_NOP; } break; }
                        if (touches(ins[j], base)) break;
                    }
                    if (m.wb) continue;
                }
                // pattern 3: p = p + c; ...; [p]  ->  [p, #c]!   (no VFP form)
                for (size_t j = k; j-- > 0 && !fpAccess(m);) {
                    int64_t c = 0;
                    if (ins[j].op == I_NOP) continue;
                    if (isStep(ins[j], base, c)) { m.wb = 2; m.imm = c; ins[j].op = I_NOP; break; }
                    if (touches(ins[j], base)) break;
                }
            }
            ins.erase(std::remove_if(ins.begin(), ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), ins.end());
        }
    }

    // ---------------------------------------------------------------- combining
    struct IrDefSite { int block = -1; int index = -1; int count = 0; };

    void irCombine() {
        IrFunction& fn = ir_;
        std::vector<IrDefSite> defs(fn.vregs.size());
        std::vector<int> uses(fn.vregs.size(), 0);
        for (size_t n = 0; n < fn.blocks.size(); ++n)
            for (size_t k = 0; k < fn.blocks[n].ins.size(); ++k) {
                const IrInst& i = fn.blocks[n].ins[k];
                irForDefs(i, [&](int v) { defs[v].block = static_cast<int>(n); defs[v].index = static_cast<int>(k); ++defs[v].count; });
                irForUses(i, [&](int v) { ++uses[v]; });
            }
        // The defining instruction of single-def, single-use t in this block before position k,
        // with none of its operands redefined in between.
        auto source = [&](int n, int k, int t) -> IrInst* {
            if (t < kFirstVreg || defs[t].count != 1 || uses[t] != 1 || defs[t].block != n || defs[t].index >= k) return nullptr;
            IrInst* def = &fn.blocks[n].ins[defs[t].index];
            std::vector<int> operands;
            irForUses(*def, [&](int v) { operands.push_back(v); });
            for (int j = defs[t].index + 1; j < k; ++j) {
                bool clobbered = false;
                irForDefs(fn.blocks[n].ins[j], [&](int v) {
                    for (int o : operands) if (o == v) clobbered = true;
                });
                if (clobbered) return nullptr;
            }
            return def;
        };
        auto retire = [&](IrInst* def) { def->op = I_NOP; };
        for (size_t n = 0; n < fn.blocks.size(); ++n) {
            auto& ins = fn.blocks[n].ins;
            for (size_t k = 0; k < ins.size(); ++k) {
                IrInst& i = ins[k];
                const int bn = static_cast<int>(n), bk = static_cast<int>(k);
                // t = op ...; v = COPY t   ->   v = op ...   (v untouched in between)
                if (i.op == I_COPY && i.d >= kFirstVreg && i.a >= kFirstVreg && i.d != i.a && irIsFp(i.d) == irIsFp(i.a) &&
                    defs[i.a].count == 1 && uses[i.a] == 1 && defs[i.a].block == bn && defs[i.a].index < bk) {
                    IrInst& def = ins[defs[i.a].index];
                    bool clean = def.op != I_BFI && !def.wb && def.op != I_CALL && def.d == i.a && def.e < 0;
                    for (int j = defs[i.a].index + 1; j < bk && clean; ++j) {
                        irForUses(ins[j], [&](int v) { if (v == i.d) clean = false; });
                        irForDefs(ins[j], [&](int v) { if (v == i.d) clean = false; });
                    }
                    if (clean) {
                        def.d = i.d;
                        ++defs[i.d].count;
                        i.op = I_NOP;
                        continue;
                    }
                }
                if ((i.op == I_LOAD || i.op == I_STORE) && i.obj < 0) {
                    for (int guard = 0; guard < 4; ++guard) {
                        IrInst* d = source(bn, bk, i.a);
                        if (!d) break;
                        if (d->op == I_ADD && d->b < 0 && i.b < 0) {
                            i.a = d->a; i.imm += static_cast<int32_t>(static_cast<uint32_t>(d->imm)); retire(d);
                        } else if (d->op == I_SUB && d->b < 0 && i.b < 0) {
                            i.a = d->a; i.imm -= static_cast<int32_t>(static_cast<uint32_t>(d->imm)); retire(d);
                        } else if (d->op == I_ADD && d->b >= 0 && d->shType == 0 && d->shAmt <= 3 && i.b < 0 && i.imm == 0 &&
                                   !irIsFp(i.op == I_LOAD ? i.d : i.c)) {
                            i.a = d->a; i.b = d->b; i.shAmt = d->shAmt; retire(d);
                        } else if (d->op == I_FRAMEADDR && i.b < 0) {
                            i.a = kPSP; i.obj = d->obj; i.imm += d->imm; retire(d);
                            break;
                        } else break;
                    }
                }
                if ((i.op == I_LOAD || i.op == I_STORE) && i.b >= 0 && i.shAmt == 0) {
                    // [x, (y << s)] where the index is a single-use shift
                    IrInst* d = source(bn, bk, i.b);
                    if (d && d->op == I_LSL && d->b < 0 && d->imm >= 1 && d->imm <= 3) { i.b = d->a; i.shAmt = static_cast<uint8_t>(d->imm); retire(d); }
                }
                if ((i.op == I_ADD || i.op == I_SUB || i.op == I_RSB || i.op == I_AND || i.op == I_ORR || i.op == I_EOR || i.op == I_BIC) &&
                    i.b >= 0 && i.shAmt == 0) {
                    auto tryShift = [&](int operand) -> bool {
                        IrInst* d = source(bn, bk, operand);
                        if (!d || d->b >= 0 || (d->op != I_LSL && d->op != I_LSR && d->op != I_ASR) || d->imm < 1 || d->imm > 31) return false;
                        uint8_t type = d->op == I_LSL ? 0 : d->op == I_LSR ? 1 : 2;
                        if (operand == i.a) { if (!irCommutative(i.op) && i.op != I_SUB && i.op != I_RSB) return false; std::swap(i.a, i.b); if (i.op == I_SUB) i.op = I_RSB; else if (i.op == I_RSB) i.op = I_SUB; }
                        i.b = d->a; i.shType = type; i.shAmt = static_cast<uint8_t>(d->imm); retire(d);
                        return true;
                    };
                    if (!tryShift(i.b) && i.a != i.b) tryShift(i.a);
                }
                if ((i.op == I_ADD) && i.b >= 0 && i.shAmt == 0) {
                    for (int side = 0; side < 2; ++side) {
                        int operand = side ? i.a : i.b, other = side ? i.b : i.a;
                        IrInst* d = source(bn, bk, operand);
                        if (d && d->op == I_MUL && d->b >= 0) {
                            int a = d->a, b = d->b; retire(d);
                            i.op = I_MLA; i.a = a; i.b = b; i.c = other;
                            break;
                        }
                    }
                }
                if (i.op == I_SUB && i.b >= 0 && i.shAmt == 0) {
                    IrInst* d = source(bn, bk, i.b);
                    if (d && d->op == I_MUL && d->b >= 0) {
                        int a = d->a, b = d->b, c = i.a; retire(d);
                        i.op = I_MLS; i.a = a; i.b = b; i.c = c;
                    }
                }
                if ((i.op == I_CONDBR || i.op == I_SELECT || i.op == I_SETCC) && !i.fcmp && !i.tst && i.b < 0 && i.imm == 0 &&
                    (i.cc == kCcEq || i.cc == kCcNe)) {
                    IrInst* d = source(bn, bk, i.a);
                    if (d && d->op == I_AND) {
                        i.tst = true; i.a = d->a; i.b = d->b; i.imm = d->imm; i.shType = d->shType; i.shAmt = d->shAmt;
                        retire(d);
                    }
                }
                if (i.op == I_AND && i.b < 0) {
                    uint32_t mask = static_cast<uint32_t>(i.imm);
                    IrInst* d = source(bn, bk, i.a);
                    if (d && (d->op == I_LSR || d->op == I_ASR) && d->b < 0 && mask && !(mask & (mask + 1u))) {
                        unsigned width = 0; for (uint32_t m = mask; m; m >>= 1) ++width;
                        if (d->imm + width <= 32u && d->imm > 0) {
                            int src = d->a; int64_t lsb = d->imm; retire(d);
                            i.op = I_UBFX; i.a = src; i.imm = lsb; i.width = static_cast<uint8_t>(width); i.b = -1;
                        }
                    }
                }
            }
        }
        for (auto& b : fn.blocks)
            b.ins.erase(std::remove_if(b.ins.begin(), b.ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), b.ins.end());
    }

    // ---------------------------------------------------------------- loops
    std::vector<std::vector<int>> irLoops_;   // loop body block lists, header first

    void irFindLoops() {
        IrFunction& fn = ir_;
        irLoops_.clear();
        const size_t nb = fn.blocks.size();
        for (auto& b : fn.blocks) b.depth = 0;
        // DFS to find back edges
        std::vector<int> state(nb, 0);
        std::vector<std::pair<int, int>> backEdges;
        std::vector<std::pair<int, size_t>> stack{{0, 0}};
        state[0] = 1;
        while (!stack.empty()) {
            auto& top = stack.back();
            auto& succ = fn.blocks[top.first].succ;
            if (top.second < succ.size()) {
                int s = succ[top.second++];
                if (state[s] == 1) backEdges.push_back({top.first, s});
                else if (state[s] == 0) { state[s] = 1; stack.push_back({s, 0}); }
            } else { state[top.first] = 2; stack.pop_back(); }
        }
        std::map<int, std::set<int>> bodies;
        for (auto [tail, header] : backEdges) {
            std::set<int>& body = bodies[header];
            body.insert(header);
            std::vector<int> work;
            if (body.insert(tail).second) work.push_back(tail);
            while (!work.empty()) {
                int n = work.back(); work.pop_back();
                for (int p : fn.blocks[n].pred) if (body.insert(p).second) work.push_back(p);
            }
        }
        for (auto& [header, body] : bodies) {
            std::vector<int> list{header};
            for (int n : body) if (n != header) list.push_back(n);
            for (int n : body) ++fn.blocks[n].depth;
            irLoops_.push_back(std::move(list));
        }
        // inner loops first
        std::sort(irLoops_.begin(), irLoops_.end(), [](const auto& x, const auto& y) { return x.size() < y.size(); });
    }

    int irPreheader(int header, const std::set<int>& inLoop) {
        std::vector<int> outside;
        for (int p : ir_.blocks[header].pred) if (!inLoop.count(p)) outside.push_back(p);
        if (outside.empty() || header == 0) return -1;
        if (outside.size() == 1u && ir_.blocks[outside[0]].succ.size() == 1u) return outside[0];
        return -2;
    }

    void irHoistInvariants() {
        IrFunction& fn = ir_;
        irFindLoops();
        if (irLoops_.empty()) return;
        // give every loop a dedicated preheader first
        for (int guard = 0; guard < 64; ++guard) {
            bool created = false;
            for (const auto& body : irLoops_) {
                std::set<int> inLoop(body.begin(), body.end());
                const int header = body[0];
                if (irPreheader(header, inLoop) != -2) continue;
                ir_.blocks.emplace_back();
                const int pre = static_cast<int>(ir_.blocks.size()) - 1;
                irPreheaders_.insert(pre);
                IrInst br; br.op = I_BR; br.t1 = header;
                fn.blocks[pre].ins.push_back(br);
                for (int p : std::vector<int>(fn.blocks[header].pred)) {
                    if (inLoop.count(p)) continue;
                    IrInst& t = fn.blocks[p].ins.back();
                    if (t.op == I_SWITCH) {
                        if (t.t2 == header) t.t2 = pre;
                        for (int& x : t.table) if (x == header) x = pre;
                        continue;
                    }
                    if (t.t1 == header) t.t1 = pre;
                    if (t.op == I_CONDBR && t.t2 == header) t.t2 = pre;
                }
                irBuildCfg();
                irFindLoops();
                created = true;
                break;
            }
            if (!created) break;
        }
        std::vector<int> defCount(fn.vregs.size(), 0);
        for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; });
        const auto loops = irLoops_;
        for (const std::vector<int>& body : loops) {
            std::set<int> inLoop(body.begin(), body.end());
            const int pre = irPreheader(body[0], inLoop);
            if (pre < 0) continue;
            std::set<int> definedInLoop;
            for (int n : body) for (auto& i : fn.blocks[n].ins) irForDefs(i, [&](int v) { definedInLoop.insert(v); });
            bool changed = true;
            while (changed) {
                changed = false;
                for (int n : body) {
                    auto& ins = fn.blocks[n].ins;
                    for (size_t k = 0; k < ins.size(); ++k) {
                        IrInst& i = ins[k];
                        if (!irPure(i) || (i.op == I_LOAD && i.a != kPR10) || i.op == I_COPY || i.op == I_BFI || i.op == I_SDIV || i.op == I_UDIV ||
                            i.d < kFirstVreg || defCount[i.d] != 1)
                            continue;
                        bool invariant = true;
                        irForUses(i, [&](int v) { if (irTracked(v) && definedInLoop.count(v)) invariant = false; });
                        if (!invariant) continue;
                        auto& target = fn.blocks[pre].ins;
                        target.insert(target.end() - 1, i);
                        definedInLoop.erase(i.d);
                        i.op = I_NOP;
                        changed = true;
                    }
                    ins.erase(std::remove_if(ins.begin(), ins.end(), [](const IrInst& x) { return x.op == I_NOP; }), ins.end());
                }
            }
        }
        irBuildCfg();
        irFindLoops();
    }

    // ---------------------------------------------------------------- legalization
    static bool irModifiedImm(uint32_t v) { uint32_t enc; return irModifiedEncode(v, enc); }
    static bool irModifiedEncode(uint32_t v, uint32_t& enc) {
        if (v <= 0xffu) { enc = v; return true; }
        uint32_t b = v & 0xffu;
        if (b && v == (b | (b << 16))) { enc = 0x100u | b; return true; }
        uint32_t hb = (v >> 8) & 0xffu;
        if (hb && v == ((hb << 8) | (hb << 24))) { enc = 0x200u | hb; return true; }
        if (b && v == b * 0x01010101u) { enc = 0x300u | b; return true; }
        for (int rot = 8; rot < 32; ++rot) {
            uint32_t unrot = (v << rot) | (v >> (32 - rot));
            if (unrot >= 0x80u && unrot <= 0xffu) { enc = (static_cast<uint32_t>(rot) << 7) | (unrot & 0x7fu); return true; }
        }
        return false;
    }
    static bool irFloatImm(uint32_t bits, uint32_t* imm8 = nullptr) {
        if (bits & 0x7ffffu) return false;
        const uint32_t b = (bits >> 29) & 1u;
        if (((bits >> 30) & 1u) == b) return false;
        const uint32_t replicated = (bits >> 25) & 0x1fu;
        if (replicated != (b ? 0x1fu : 0u)) return false;
        if (imm8) *imm8 = ((bits >> 31) << 7) | (b << 6) | ((bits >> 19) & 0x3fu);
        return true;
    }

    uint32_t irObjectAreaBytes_ = 0;

    void irLayoutObjects() {
        IrFunction& fn = ir_;
        std::vector<int> order;
        for (size_t k = 0; k < fn.objs.size(); ++k) if (!fn.objs[k].incoming && !fn.objs[k].spill) order.push_back(static_cast<int>(k));
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return fn.objs[x].size < fn.objs[y].size; });
        uint32_t next = alignUp(fn.outgoingBytes, 8u);
        // The largest scratch area is laid out last; the others start with it.
        int scratch = -1;
        for (int k : order) if (fn.objs[k].scratch) scratch = k;
        for (int k : order) {
            if (fn.objs[k].scratch && k != scratch) continue;
            next = alignUp(next, fn.objs[k].align);
            fn.objs[k].offset = static_cast<int32_t>(next);
            next += alignUp(fn.objs[k].size, 4u);
        }
        for (int k : order) if (fn.objs[k].scratch) fn.objs[k].offset = fn.objs[scratch].offset;
        irObjectAreaBytes_ = alignUp(next, 8u);
    }

    bool irMemoryOffsetOk(const IrInst& i, int64_t total) const {
        const bool fp = irIsFp(i.op == I_LOAD ? i.d : i.c);
        if (i.b >= 0) return total == 0 && !fp;
        if (fp) return (total & 3) == 0 && total >= -1020 && total <= 1020;
        return total >= -255 && total <= 4095;
    }

    void irLegalize() {
        IrFunction& fn = ir_;
        for (auto& block : fn.blocks) {
            if (!block.reachable) continue;
            std::vector<IrInst> out;
            out.reserve(block.ins.size());
            auto materialize = [&](uint32_t value) {
                IrInst m; m.op = I_IMM; m.d = irNewVreg(); m.imm = value; out.push_back(m); return m.d;
            };
            for (IrInst i : block.ins) {
                if (irIsAlu(i.op) && i.b < 0) {
                    uint32_t k = static_cast<uint32_t>(i.imm);
                    bool ok = false;
                    switch (i.op) {
                        case I_ADD: case I_SUB:
                            if (k <= 4095u || irModifiedImm(k)) ok = true;
                            else if ((0u - k) <= 4095u || irModifiedImm(0u - k)) { i.op = i.op == I_ADD ? I_SUB : I_ADD; i.imm = 0u - k; ok = true; }
                            break;
                        case I_RSB: case I_EOR: ok = irModifiedImm(k); break;
                        case I_AND:
                            if (irModifiedImm(k) || k == 0xffu || k == 0xffffu) ok = true;
                            else if (irModifiedImm(~k)) { i.op = I_BIC; i.imm = ~k; ok = true; }
                            else if (!(k & (k + 1u))) ok = true;  // low mask -> UBFX
                            break;
                        case I_BIC: ok = irModifiedImm(k); if (!ok && irModifiedImm(~k)) { i.op = I_AND; i.imm = ~k; ok = true; } break;
                        case I_ORR: ok = irModifiedImm(k) || irModifiedImm(~k); break;
                        case I_LSL: case I_LSR: case I_ASR: ok = k >= 1u && k <= 31u; break;
                        default: ok = false;
                    }
                    if (!ok) { i.b = materialize(k); i.imm = 0; }
                }
                if ((i.op == I_SETCC || i.op == I_SELECT || i.op == I_CONDBR) && !i.fcmp && i.b < 0) {
                    uint32_t k = static_cast<uint32_t>(i.imm);
                    if (i.tst ? !irModifiedImm(k) : (!irModifiedImm(k) && !irModifiedImm(0u - k))) { i.b = materialize(k); i.imm = 0; }
                }
                if (i.op == I_SWITCH && i.b < 0 && !irModifiedImm(static_cast<uint32_t>(i.imm - 1))) i.b = materialize(static_cast<uint32_t>(i.imm - 1));
                if (i.op == I_FIMM && !irFloatImm(static_cast<uint32_t>(i.imm))) {
                    int core = materialize(static_cast<uint32_t>(i.imm));
                    int d = i.d; i = IrInst{}; i.op = I_TOF; i.d = d; i.a = core;
                }
                if (i.op == I_LOAD || i.op == I_STORE) {
                    if (i.obj >= 0 && fn.objs[i.obj].incoming) { out.push_back(i); continue; }
                    int64_t total = i.imm + (i.obj >= 0 ? fn.objs[i.obj].offset : 0);
                    if (!irMemoryOffsetOk(i, total)) {
                        int base;
                        if (i.obj >= 0) {
                            IrInst f; f.op = I_FRAMEADDR; f.d = irNewVreg(); f.obj = i.obj; f.imm = i.imm; out.push_back(f); base = f.d;
                        } else {
                            base = i.a;
                            if (i.b >= 0) {
                                IrInst a; a.op = I_ADD; a.d = irNewVreg(); a.a = base; a.b = i.b; a.shAmt = i.shAmt; out.push_back(a); base = a.d;
                            }
                            if (i.imm) {
                                IrInst a; a.op = I_ADD; a.d = irNewVreg(); a.a = base; a.imm = static_cast<uint32_t>(i.imm);
                                uint32_t k = static_cast<uint32_t>(i.imm);
                                if (!(k <= 4095u || irModifiedImm(k))) {
                                    if ((0u - k) <= 4095u || irModifiedImm(0u - k)) { a.op = I_SUB; a.imm = 0u - k; }
                                    else { a.b = materialize(k); a.imm = 0; }
                                }
                                out.push_back(a); base = a.d;
                            }
                        }
                        i.a = base; i.b = -1; i.shAmt = 0; i.imm = 0; i.obj = -1;
                    }
                }
                if (i.op == I_ADD && i.b < 0 && irGlobalBase(i.a) && static_cast<uint32_t>(i.imm) > 4095u &&
                    !irModifiedImm(static_cast<uint32_t>(i.imm))) {
                    i.b = materialize(static_cast<uint32_t>(i.imm)); i.imm = 0;
                }
                out.push_back(i);
            }
            block.ins = std::move(out);
        }
    }
