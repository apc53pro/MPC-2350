    // =====================================================================
    // Register allocation: iterated register coalescing (George & Appel)
    // over core (r0-r7, r11, r12, lr) and binary32 (s0-s31) classes.
    // Calls clobber r0-r3, r12, lr and s0-s15, so values live across a
    // call land in callee-saved registers or are spilled.
    // =====================================================================
    std::vector<int> irColor_;
    std::vector<int> irCoreOrder_;
    uint32_t irSpillBytes_ = 0;

    struct IrMove { int block, index, dst, src; int state = 0; };  // 0 worklist,1 active,2 coalesced,3 constrained,4 frozen

    bool irAllocateOnce(std::vector<int>& spilled) {
        IrFunction& fn = ir_;
        const int n = static_cast<int>(fn.vregs.size());
        const bool leaf = !fn.hasCalls;
        irCoreOrder_ = leaf ? std::vector<int>{0, 1, 2, 3, 12, 4, 5, 6, 7, 14}
                            : std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 12, 14};
        if (!irR11Reserved_) irCoreOrder_.push_back(11);
        const int kCore = static_cast<int>(irCoreOrder_.size()), kFp = 32;
        auto K = [&](int v) { return irIsFp(v) ? kFp : kCore; };
        auto precolored = [&](int v) { return v < kFirstVreg; };

        irLiveness();
        std::vector<double> cost(n, 0.0);
        std::vector<char> present(n, 0);
        for (auto& b : fn.blocks) {
            if (!b.reachable) continue;
            double w = std::pow(10.0, std::min(b.depth, 4));
            for (auto& i : b.ins) {
                irForUses(i, [&](int v) { if (v >= kFirstVreg) { cost[v] += w; present[v] = 1; } });
                irForDefs(i, [&](int v) { if (v >= kFirstVreg) { cost[v] += w; present[v] = 1; } });
            }
        }

        std::unordered_set<uint64_t> adjSet;
        std::vector<std::vector<int>> adjList(n);
        std::vector<int> degree(n, 0);
        for (int v = 0; v < kFirstVreg; ++v) degree[v] = 1 << 28;
        auto key = [&](int u, int v) { return (static_cast<uint64_t>(static_cast<uint32_t>(u)) << 32) | static_cast<uint32_t>(v); };
        auto addEdge = [&](int u, int v) {
            if (u == v || !irTracked(u) || !irTracked(v) || irIsFp(u) != irIsFp(v)) return;
            if (adjSet.count(key(u, v))) return;
            adjSet.insert(key(u, v)); adjSet.insert(key(v, u));
            if (!precolored(u)) { adjList[u].push_back(v); ++degree[u]; }
            if (!precolored(v)) { adjList[v].push_back(u); ++degree[v]; }
        };

        std::vector<IrMove> moves;
        std::vector<std::vector<int>> moveList(n);
        for (size_t bn = 0; bn < fn.blocks.size(); ++bn) {
            auto& b = fn.blocks[bn];
            if (!b.reachable) continue;
            IrBits live = irLiveOut_[bn];
            for (size_t k = b.ins.size(); k-- > 0;) {
                const IrInst& i = b.ins[k];
                const bool isMove = i.op == I_COPY && irTracked(i.d) && irTracked(i.a) && irIsFp(i.d) == irIsFp(i.a);
                if (isMove) {
                    live.clear(i.a);
                    int m = static_cast<int>(moves.size());
                    moves.push_back({static_cast<int>(bn), static_cast<int>(k), i.d, i.a, 0});
                    moveList[i.d].push_back(m); moveList[i.a].push_back(m);
                }
                if (i.op == I_CALL && i.a >= 0) addEdge(i.a, kPLR);  // BLX cannot use lr
                std::vector<int> defs;
                irForDefs(i, [&](int v) { if (irTracked(v)) defs.push_back(v); });
                for (int d : defs) live.set(d);
                for (int d : defs) live.each([&](int l) { addEdge(l, d); });
                for (int d : defs) live.clear(d);
                irForUses(i, [&](int v) { if (irTracked(v)) live.set(v); });
            }
            // values live into the entry block conflict with nothing defined; nothing to do
        }

        std::vector<int> alias(n), color(n, -1);
        for (int v = 0; v < n; ++v) alias[v] = v;
        for (int v = 0; v < kFirstVreg; ++v) color[v] = v;
        enum : uint8_t { W_NONE, W_SIMPLIFY, W_FREEZE, W_SPILL, W_SPILLED, W_COALESCED, W_COLORED, W_STACK };
        std::vector<uint8_t> where(n, W_NONE);
        std::vector<int> selectStack;
        std::vector<int> simplifyWL, freezeWL, spillWL;
        std::vector<int> worklistMoves;
        for (size_t m = 0; m < moves.size(); ++m) worklistMoves.push_back(static_cast<int>(m));

        auto nodeMoves = [&](int v, std::vector<int>& out) {
            out.clear();
            for (int m : moveList[v]) if (moves[m].state == 0 || moves[m].state == 1) out.push_back(m);
        };
        auto moveRelated = [&](int v) {
            for (int m : moveList[v]) if (moves[m].state == 0 || moves[m].state == 1) return true;
            return false;
        };
        auto adjacent = [&](int v, std::vector<int>& out) {
            out.clear();
            for (int a : adjList[v]) if (where[a] != W_STACK && where[a] != W_COALESCED) out.push_back(a);
        };
        auto pushTo = [&](int v, uint8_t list) {
            where[v] = list;
            if (list == W_SIMPLIFY) simplifyWL.push_back(v);
            else if (list == W_FREEZE) freezeWL.push_back(v);
            else if (list == W_SPILL) spillWL.push_back(v);
        };
        for (int v = kFirstVreg; v < n; ++v) {
            if (!present[v]) continue;
            if (degree[v] >= K(v)) pushTo(v, W_SPILL);
            else if (moveRelated(v)) pushTo(v, W_FREEZE);
            else pushTo(v, W_SIMPLIFY);
        }
        std::vector<int> scratch, scratch2;
        auto enableMoves = [&](int v) {
            std::vector<int> ms; nodeMoves(v, ms);
            for (int m : ms) if (moves[m].state == 1) { moves[m].state = 0; worklistMoves.push_back(m); }
        };
        auto decrementDegree = [&](int v) {
            if (precolored(v)) return;
            int d = degree[v]--;
            if (d == K(v)) {
                std::vector<int> adj; adjacent(v, adj);
                enableMoves(v);
                for (int a : adj) enableMoves(a);
                if (where[v] == W_SPILL) {
                    where[v] = W_NONE;
                    if (moveRelated(v)) pushTo(v, W_FREEZE); else pushTo(v, W_SIMPLIFY);
                }
            }
        };
        auto getAlias = [&](int v) { while (where[v] == W_COALESCED) v = alias[v]; return v; };
        auto addWorkList = [&](int u) {
            if (!precolored(u) && !moveRelated(u) && degree[u] < K(u) && where[u] == W_FREEZE) {
                where[u] = W_NONE; pushTo(u, W_SIMPLIFY);
            }
        };
        auto ok = [&](int t, int r) {
            return degree[t] < K(t) || precolored(t) || adjSet.count(key(t, r));
        };
        auto conservative = [&](const std::vector<int>& nodes, int k) {
            int count = 0;
            for (int v : nodes) if (degree[v] >= k) ++count;
            return count < k;
        };
        auto combine = [&](int u, int v) {
            where[v] = W_COALESCED;  // removed from freeze/spill lists lazily
            alias[v] = u;
            for (int m : moveList[v]) moveList[u].push_back(m);
            enableMoves(v);
            std::vector<int> adj; adjacent(v, adj);
            for (int t : adj) { addEdge(t, u); decrementDegree(t); }
            if (degree[u] >= K(u) && where[u] == W_FREEZE) { where[u] = W_NONE; pushTo(u, W_SPILL); }
            if (cost[v] > 0) cost[u] += cost[v];
            if (fn.vregs[v].noSpill) fn.vregs[u].noSpill = true;
        };
        auto freezeMoves = [&](int u) {
            std::vector<int> ms; nodeMoves(u, ms);
            for (int m : ms) {
                int x = getAlias(moves[m].dst), y = getAlias(moves[m].src);
                int v = y == getAlias(u) ? x : y;
                if (moves[m].state == 1) moves[m].state = 4;
                else if (moves[m].state == 0) moves[m].state = 4;
                if (!precolored(v) && !moveRelated(v) && degree[v] < K(v) && where[v] == W_FREEZE) {
                    where[v] = W_NONE; pushTo(v, W_SIMPLIFY);
                }
            }
        };
        auto popValid = [&](std::vector<int>& list, uint8_t tag) -> int {
            while (!list.empty()) {
                int v = list.back(); list.pop_back();
                if (where[v] == tag) return v;
            }
            return -1;
        };

        for (;;) {
            int v = popValid(simplifyWL, W_SIMPLIFY);
            if (v >= 0) {
                where[v] = W_STACK; selectStack.push_back(v);
                std::vector<int> adj; adjacent(v, adj);
                for (int a : adj) decrementDegree(a);
                continue;
            }
            if (!worklistMoves.empty()) {
                int m = worklistMoves.back(); worklistMoves.pop_back();
                if (moves[m].state != 0) continue;
                int x = getAlias(moves[m].dst), y = getAlias(moves[m].src);
                int u = x, w = y;
                if (precolored(y)) { u = y; w = x; }
                if (u == w) { moves[m].state = 2; addWorkList(u); }
                else if (precolored(w) || adjSet.count(key(u, w)) || irIsFp(u) != irIsFp(w)) { moves[m].state = 3; addWorkList(u); addWorkList(w); }
                else {
                    bool george = false;
                    if (precolored(u)) {
                        // u must also be an allowed color for w
                        bool allowed = irIsFp(u) || std::find(irCoreOrder_.begin(), irCoreOrder_.end(), u) != irCoreOrder_.end();
                        if (allowed) {
                            george = true;
                            adjacent(w, scratch);
                            for (int t : scratch) if (!ok(t, u)) { george = false; break; }
                        }
                    } else {
                        adjacent(u, scratch); adjacent(w, scratch2);
                        std::vector<int> both = scratch;
                        for (int t : scratch2) if (std::find(both.begin(), both.end(), t) == both.end()) both.push_back(t);
                        george = conservative(both, K(u));
                    }
                    if (george) { moves[m].state = 2; combine(u, w); addWorkList(u); }
                    else moves[m].state = 1;
                }
                continue;
            }
            v = popValid(freezeWL, W_FREEZE);
            if (v >= 0) {
                where[v] = W_NONE; pushTo(v, W_SIMPLIFY);
                freezeMoves(v);
                continue;
            }
            // select a spill candidate: lowest cost / degree, never a noSpill temp if avoidable
            int best = -1; double bestScore = 0;
            for (int c : spillWL) {
                if (where[c] != W_SPILL) continue;
                double score = fn.vregs[c].noSpill ? 1e30 : cost[c] / std::max(1, degree[c]);
                if (best < 0 || score < bestScore) { best = c; bestScore = score; }
            }
            if (best >= 0) {
                where[best] = W_NONE; pushTo(best, W_SIMPLIFY);
                freezeMoves(best);
                continue;
            }
            break;
        }

        // values tested with cbz/cbnz prefer low registers
        std::vector<char> wantsLow(n, 0);
        for (auto& b : fn.blocks)
            for (auto& i : b.ins)
                if (i.op == I_CONDBR && !i.fcmp && !i.tst && i.b < 0 && i.imm == 0 && i.a >= kFirstVreg) wantsLow[i.a] = 1;
        // assign colors
        std::vector<int> preferred;
        while (!selectStack.empty()) {
            int v = selectStack.back(); selectStack.pop_back();
            std::vector<char> used(kFirstVreg, 0);
            for (int a : adjList[v]) {
                int r = getAlias(a);
                if (where[r] == W_COLORED || precolored(r)) used[color[r]] = 1;
            }
            int chosen = -1;
            // biased coloring toward move partners
            for (int m : moveList[v]) {
                int other = getAlias(moves[m].dst) == getAlias(v) ? getAlias(moves[m].src) : getAlias(moves[m].dst);
                if (other == v) continue;
                if ((where[other] == W_COLORED || precolored(other)) && color[other] >= 0 && !used[color[other]]) {
                    int c = color[other];
                    bool allowed = irIsFp(v) ? (c >= kPS0) : std::find(irCoreOrder_.begin(), irCoreOrder_.end(), c) != irCoreOrder_.end();
                    if (allowed) { chosen = c; break; }
                }
            }
            if (chosen < 0) {
                if (irIsFp(v)) { for (int s = 0; s < 32 && chosen < 0; ++s) if (!used[kPS0 + s]) chosen = kPS0 + s; }
                else {
                    int root = getAlias(v);
                    if (wantsLow[v] || wantsLow[root])
                        for (int c : irCoreOrder_) if (c < 8 && !used[c]) { chosen = c; break; }
                    if (chosen < 0) for (int c : irCoreOrder_) if (!used[c]) { chosen = c; break; }
                }
            }
            if (chosen < 0) { where[v] = W_SPILLED; spilled.push_back(v); }
            else { where[v] = W_COLORED; color[v] = chosen; }
        }
        for (int v = kFirstVreg; v < n; ++v)
            if (where[v] == W_COALESCED) color[v] = color[getAlias(v)];
        irColor_ = color;
        return spilled.empty();
    }

    // Single-definition values that are cheap to recompute instead of reload.
    void irFindRemat() {
        std::vector<int> defCount(ir_.vregs.size(), 0);
        std::vector<const IrInst*> def(ir_.vregs.size(), nullptr);
        for (auto& b : ir_.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; def[v] = &i; });
        for (size_t v = kFirstVreg; v < ir_.vregs.size(); ++v) {
            ir_.vregs[v].remat = -1;
            if (defCount[v] != 1 || !def[v]) continue;
            const IrInst& i = *def[v];
            if (i.op == I_IMM || i.op == I_FRAMEADDR ||
                (i.op == I_ADD && i.b < 0 && (irGlobalBase(i.a) || i.a == kPR10 || i.a == kPSP)))
                ir_.vregs[v].remat = 1;
        }
    }

    // Stack slots for the spilled values: values that are never live at the
    // same time share one. Uses the liveness irAllocateOnce just computed, so
    // it must run before the code changes. Returns the slot count.
    int irColorSpillSlots(const std::vector<int>& values, std::unordered_map<int, int>& slot) {
        std::unordered_map<int, int> index;
        for (int v : values) { int k = static_cast<int>(index.size()); index[v] = k; }
        std::vector<std::set<int>> conflicts(values.size());
        for (size_t bn = 0; bn < ir_.blocks.size(); ++bn) {
            auto& b = ir_.blocks[bn];
            if (!b.reachable) continue;
            std::set<int> live;
            irLiveOut_[bn].each([&](int v) { auto f = index.find(v); if (f != index.end()) live.insert(f->second); });
            for (size_t k = b.ins.size(); k-- > 0;) {
                const IrInst& i = b.ins[k];
                std::vector<int> defs;
                irForDefs(i, [&](int v) { auto f = index.find(v); if (f != index.end()) defs.push_back(f->second); });
                for (int d : defs) live.insert(d);
                for (int d : defs) for (int l : live) if (l != d) { conflicts[d].insert(l); conflicts[l].insert(d); }
                for (int d : defs) live.erase(d);
                irForUses(i, [&](int v) { auto f = index.find(v); if (f != index.end()) live.insert(f->second); });
            }
        }
        std::vector<int> chosen(values.size(), -1);
        int count = 0;
        for (size_t k = 0; k < values.size(); ++k) {
            std::set<int> used;
            for (int other : conflicts[k]) if (chosen[other] >= 0) used.insert(chosen[other]);
            int s = 0;
            while (used.count(s)) ++s;
            chosen[k] = s; slot[values[k]] = s;
            count = std::max(count, s + 1);
        }
        return count;
    }

    void irRewriteSpills(const std::vector<int>& spilled) {
        IrFunction& fn = ir_;
        std::vector<int> defCount(fn.vregs.size(), 0);
        std::vector<IrInst> rematDef(fn.vregs.size());
        for (auto& b : fn.blocks) for (auto& i : b.ins) irForDefs(i, [&](int v) { ++defCount[v]; });
        for (auto& b : fn.blocks) for (auto& i : b.ins) if (i.d >= 0 && i.d < static_cast<int>(fn.vregs.size())) rematDef[i.d] = i;
        std::unordered_map<int, int> slotOf;
        std::set<int> remat;
        std::vector<int> stored;
        for (int v : spilled) {
            if (fn.vregs[v].remat >= 0 && defCount[v] == 1) remat.insert(v);
            else stored.push_back(v);
        }
        std::unordered_map<int, int> slotIndex;
        const int slots = irColorSpillSlots(stored, slotIndex);
        const int firstObj = static_cast<int>(fn.objs.size());
        for (int v : stored) slotOf[v] = firstObj + slotIndex[v];
        for (int k = 0; k < slots; ++k) {
            IrFrameObj o; o.spill = true; o.size = 4; o.align = 4;
            o.offset = static_cast<int32_t>(irObjectAreaBytes_ + irSpillBytes_);
            irSpillBytes_ += 4;
            fn.objs.push_back(o);
        }
        auto access = [&](std::vector<IrInst>& out, IrOpc op, int value, int slot) {
            IrInst m; m.op = op; m.width = 4; m.obj = slot; m.a = kPSP;
            const int32_t offset = fn.objs[slot].offset;
            const bool fp = irIsFp(value);
            const bool fits = fp ? (offset <= 1020) : (offset <= 4095);
            if (!fits) {
                IrInst f; f.op = I_FRAMEADDR; f.d = irNewVreg(); f.obj = slot; ir_.vregs[f.d].noSpill = true; out.push_back(f);
                m.a = f.d; m.obj = -1;
            }
            if (op == I_LOAD) m.d = value; else m.c = value;
            out.push_back(m);
        };
        for (auto& b : fn.blocks) {
            std::vector<IrInst> out;
            out.reserve(b.ins.size());
            for (IrInst i : b.ins) {
                if (i.op == I_NOP) continue;
                bool isDef = i.d >= 0 && (remat.count(i.d) || slotOf.count(i.d)) &&
                             i.op != I_STORE && i.op != I_CONDBR && i.op != I_BR && i.op != I_RET && i.op != I_CALL;
                if (isDef && remat.count(i.d)) continue;  // recomputed at each use
                std::unordered_map<int, int> replaced;
                auto mapUse = [&](int v) -> int {
                    if (v < 0) return v;
                    if (!remat.count(v) && !slotOf.count(v)) return v;
                    auto r = replaced.find(v);
                    if (r != replaced.end()) return r->second;
                    int t = irNewVreg(irIsFp(v));
                    ir_.vregs[t].noSpill = true;
                    if (remat.count(v)) { IrInst c = rematDef[v]; c.d = t; out.push_back(c); }
                    else access(out, I_LOAD, t, slotOf[v]);
                    replaced[v] = t;
                    return t;
                };
                if ((i.op == I_LOAD || i.op == I_STORE) && i.wb && slotOf.count(i.a)) {
                    const int original = i.a;
                    int t = mapUse(original);
                    if (i.op == I_STORE) i.c = mapUse(i.c);
                    i.a = t;
                    int spilledDef = -1;
                    if (i.op == I_LOAD && (remat.count(i.d) || slotOf.count(i.d))) {
                        spilledDef = i.d;
                        i.d = irNewVreg(irIsFp(i.d)); ir_.vregs[i.d].noSpill = true;
                    }
                    out.push_back(i);
                    access(out, I_STORE, t, slotOf[original]);
                    if (spilledDef >= 0 && slotOf.count(spilledDef)) access(out, I_STORE, i.d, slotOf[spilledDef]);
                    continue;
                }
                if (i.op == I_BFI && slotOf.count(i.d)) {
                    const int original = i.d;
                    int t = mapUse(original);
                    i.b = mapUse(i.b);
                    i.d = t;
                    out.push_back(i);
                    access(out, I_STORE, t, slotOf[original]);
                    continue;
                }
                irMapUses(i, mapUse);
                int spilledDef = -1;
                if (isDef) {
                    spilledDef = i.d;
                    auto r = replaced.find(i.d);
                    int t = r != replaced.end() ? r->second : irNewVreg(irIsFp(i.d));
                    ir_.vregs[t].noSpill = true;
                    i.d = t;
                }
                out.push_back(i);
                if (spilledDef >= 0) access(out, I_STORE, i.d, slotOf[spilledDef]);
            }
            b.ins = std::move(out);
        }
    }

    void irAllocate() {
        irSpillBytes_ = 0;
        for (int round = 0; round < 24; ++round) {
            irFindRemat();
            std::vector<int> spilled;
            if (irAllocateOnce(spilled)) return;
            irRewriteSpills(spilled);
        }
        irFail("register allocation did not converge");
    }
