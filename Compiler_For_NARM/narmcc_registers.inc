    struct RegisterHome {bool fp;unsigned reg;unsigned words;};
    std::unordered_map<uint32_t,RegisterHome> localRegisters_;
    unsigned fpLocalWords_=0;
    bool extraCoreUsed_=false;
    const RegisterHome* registerHome(const VariableLocation& location) const {
        if(location.global)return nullptr;
        auto it=localRegisters_.find(location.offset);
        return it==localRegisters_.end()?nullptr:&it->second;
    }
    // Conservative whole-function allocation: each selected scalar owns its
    // callee-saved home for the entire function, including joins/backedges.
    // Address-exposed and volatile values retain their memory homes. Ranking
    // weights loop uses; pressure spills whole values to their original frame.
    void allocateFunctionRegisters(Function& function) {
        localRegisters_.clear();fpLocalWords_=0;extraCoreUsed_=false;localSaveBytes_=0;
        if(optimizationLevel_<1)return;
        std::unordered_map<std::string,uint64_t> uses;
        std::set<std::string> exposed;
        std::function<void(const Expr*,uint64_t,bool)> expr;
        expr=[&](const Expr* e,uint64_t weight,bool address) {
            if(!e)return;
            if(e->kind==ExprKind::Variable){uses[e->text]+=weight;if(address)exposed.insert(e->text);}
            bool escaping=address||(e->kind==ExprKind::Unary&&e->text=="&");
            expr(e->lhs.get(),weight,escaping);expr(e->rhs.get(),weight,address);expr(e->third.get(),weight,address);
            for(auto& a:e->args)expr(a.get(),weight,address);
        };
        struct Candidate {std::string name;NType type;uint32_t offset;uint64_t score;};
        std::vector<Candidate> values;
        for(const Parameter& p:function.params)values.push_back({p.name,p.type,p.frameOffset,0});
        std::function<void(const Stmt*,uint64_t)> walk=[&](const Stmt* st,uint64_t weight) {
            if(!st)return;
            if(st->kind==StmtKind::Declaration&&!st->staticStorage)
                values.push_back({st->name,st->declType,st->frameOffset,0});
            if(st->kind==StmtKind::For||st->kind==StmtKind::While||st->kind==StmtKind::DoWhile)
                weight=std::min<uint64_t>(weight*8u,4096u);
            expr(st->init.get(),weight,false);expr(st->expr.get(),weight,false);
            expr(st->expr2.get(),weight,false);expr(st->expr3.get(),weight,false);
            for(auto& init:st->aggregateInitializers)expr(init.value.get(),weight,false);
            for(auto& child:st->statements)walk(child.get(),weight);
            walk(st->body.get(),weight);walk(st->other.get(),weight);
        };
        walk(function.body.get(),1);
        for(Candidate& value:values)value.score=uses[value.name];
        std::stable_sort(values.begin(),values.end(),[](const Candidate& a,const Candidate& b){return a.score>b.score;});
        unsigned cores=0,fp=0;
        // Images with SRAM-preferred data use r11 as its process-wide base.
        const unsigned coreHomes = fastData_.empty() && !fastBssBytes_ ? 2u : 1u;
        for(const Candidate& v:values) {
            if(v.score<2 || exposed.count(v.name)||v.type.volatileValue||v.type.isArray()||v.type.isVoid()||
               (!v.type.isPointer()&&(v.type.base==BaseType::Struct||v.type.base==BaseType::Union)))continue;
            unsigned words=v.type.isWide()?2u:1u;
            if(!v.type.isFloat() && words==1u && cores<coreHomes) {
                localRegisters_[v.offset]={false,cores++==0?6u:11u,1u};extraCoreUsed_=true;
            } else if(fp+words<=16u && v.score>=4u) {
                localRegisters_[v.offset]={true,16u+fp,words};fp+=words;
            }
        }
        fpLocalWords_=(fp+1u)&~1u;
        localSaveBytes_=(extraCoreUsed_?8u:0u)+fpLocalWords_*4u;
        if(fpLocalWords_)usesFpu_=true;
    }
    void loadRegisterHome(const RegisterHome& home) {
        if(home.fp){out_.floatToCore(0,home.reg);if(home.words==2u)out_.floatToCore(1,home.reg+1u);}
        else out_.movReg(0,home.reg);
    }
    void storeRegisterHome(const RegisterHome& home) {
        if(home.fp){out_.floatFromCore(home.reg,0);if(home.words==2u)out_.floatFromCore(home.reg+1u,1);}
        else out_.movReg(home.reg,0);
    }
    bool mappedVariable(Expr* expression,VariableLocation& location) {
        if(expression->kind!=ExprKind::Variable)return false;
        if(!tryLookupVariable(expression->text,location))return false;
        return registerHome(location)!=nullptr;
    }
    NType emitRegisterAssignment(Expr* expression,unsigned depth,const VariableLocation& location) {
        NType target=location.type;
        if(expression->text=="="||expression->text.empty())emitConvertedExpression(expression->rhs.get(),target,depth+2u);
        else {
            std::string op=expression->text.substr(0,expression->text.size()-1u);
            NType rhs=inferExpressionType(expression->rhs.get());
            loadVariable(location);
            NType result;
            if(target.isWide()||rhs.isWide()) {
                NType common=(op=="<<"||op==">>")?narmPromote(target):narmArithmeticType(target,rhs);
                if(common.isPointer()) {
                    storeFrame(0,spillOffset(depth));NType actual=emitExpression(expression->rhs.get(),depth+2u);
                    convertValue(actual,{BaseType::I32,0},expression->where);out_.movReg(1,0);loadFrame(0,spillOffset(depth));
                    result=emitBinaryOperation(op,target,{BaseType::I32,0},expression->where);
                } else {
                    convertValue(target,common,expression->where);storePairFrame(spillOffset(depth));
                    NType actual=emitExpression(expression->rhs.get(),depth+2u);
                    convertValue(actual,(op=="<<"||op==">>")?NType{BaseType::U32,0}:common,expression->where);
                    restoreLeftPair(spillOffset(depth));
                    if(common.isWide())result=emitWideOperation(op,common,expression->where);
                    else{out_.movReg(1,2);result=emitBinaryOperation(op,common,common,expression->where);}
                }
            } else {
                storeFrame(0,spillOffset(depth));NType actual=emitExpression(expression->rhs.get(),depth+2u);
                out_.movReg(1,0);loadFrame(0,spillOffset(depth));result=emitBinaryOperation(op,target,actual,expression->where);
            }
            convertValue(result,target,expression->where);
        }
        storeVariable(location);return target;
    }
    NType emitRegisterIncDec(Expr* expression,unsigned depth,const VariableLocation& location) {
        NType type=location.type;loadVariable(location);
        if(expression->postfix){if(type.isWide())storePairFrame(spillOffset(depth));else storeFrame(0,spillOffset(depth));}
        if(type.isWide()) {
            out_.movImm(2,type.isFloat()?0u:1u);out_.movImm(3,type.isFloat()?0x3ff00000u:0u);
            emitWideOperation(expression->text=="++"?"+":"-",type,expression->where);
        } else {
            out_.movImm(1,type.isPointer()?type.elementType().objectBytes():1u);
            // Pointer increments already have a byte stride here.
            if(type.isPointer()){if(expression->text=="++")out_.add(0,0,1);else out_.sub(0,0,1);}
            else{NType result=emitBinaryOperation(expression->text=="++"?"+":"-",type,{BaseType::I32,0},expression->where);convertValue(result,type,expression->where);}
        }
        storeVariable(location);
        if(expression->postfix){if(type.isWide())loadPairFrame(spillOffset(depth));else loadFrame(0,spillOffset(depth));}
        return type;
    }
