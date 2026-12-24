    // 64-bit scalar expression ABI: low word r0, high word r1. Binary operands
    // use r0:r1 and r2:r3. AAPCS public arguments align pairs to even words.
    void storePairFrame(uint32_t offset) {storeFrame(0,offset);storeFrame(1,offset+4u);}
    void loadPairFrame(uint32_t offset) {addressFrame(4,offset);out_.load(0,4);out_.load(1,4,4);}
    void restoreLeftPair(uint32_t offset) {
        addressFrame(4,offset);out_.movReg(2,0);out_.movReg(3,1);
        out_.load(0,4);out_.load(1,4,4);
    }

    void emitNumericService(uint32_t operation) {
        imports_.insert({0x0012u,1});apiMinor_=std::max<uint16_t>(apiMinor_,17);
        // Temporary record is on the process stack, separate from expression
        // spill slots. Nested calls and conversions cannot overwrite it.
        out_.adjustSp(32,true);out_.movReg(4,13);
        out_.store(0,4,0);out_.store(1,4,4);out_.store(2,4,8);out_.store(3,4,12);
        out_.movImm(0,0);out_.store(0,4,16);out_.store(0,4,20);
        out_.movImm(0,operation);out_.store(0,4,24);out_.store(4,4,28);
        out_.movReg(2,4);out_.addImm(2,24);
        out_.movReg(4,10);out_.load(4,4,8);out_.load(4,4,16);
        out_.movReg(0,10);out_.movImm(1,0x12);out_.movImm(3,2);out_.blx(4);
        std::string ok=newLabel("numeric_ok");out_.cmpImm(0,0);out_.branchIf(0,ok);
        // A service failure must not silently turn an arithmetic result into
        // zero. Exit through the existing checked runtime unwind boundary.
        out_.movReg(1,0);out_.movReg(0,10);
        out_.movReg(4,10);out_.load(4,4,8);out_.load(4,4,24);out_.blx(4);
        out_.label(ok);out_.movReg(2,13);out_.load(0,2,16);out_.load(1,2,20);
        out_.adjustSp(32,false);
    }

    void emitWideConversion(const NType& from,const NType& to,const Token& where) {
        if ((from.isPointer()&&to.isFloat())||(from.isFloat()&&to.isPointer()))
            failAt(where,"cannot convert between a pointer and a floating value");
        if (from.isVoid() || to.isArray())failAt(where,"invalid scalar conversion");
        if(to.isVoid())return;
        if(!from.isFloat() && !to.isFloat()) {
            if(to.isWide() && !from.isWide()) {
                if(from.isUnsigned())out_.movImm(1,0);else out_.asrImm(1,0,31);
            }
        } else if(from.base==BaseType::F64 && to.base==BaseType::F64 && !to.isPointer()) {
            return;
        } else {
            uint32_t op;
            if(to.base==BaseType::F64 && !to.isPointer())
                op=from.isFloat32()?NARM_NUM_F32_TO_F64:from.isWide()?
                    (from.isUnsigned()?NARM_NUM_U64_TO_F64:NARM_NUM_I64_TO_F64):
                    (from.isUnsigned()?NARM_NUM_U32_TO_F64:NARM_NUM_I32_TO_F64);
            else if(from.base==BaseType::F64 && !from.isPointer())
                op=to.isFloat32()?NARM_NUM_F64_TO_F32:to.isWide()?
                    (to.isUnsigned()?NARM_NUM_F64_TO_U64:NARM_NUM_F64_TO_I64):
                    (to.isUnsigned()?NARM_NUM_F64_TO_U32:NARM_NUM_F64_TO_I32);
            else if(to.isFloat32())op=from.isUnsigned()?NARM_NUM_U64_TO_F32:NARM_NUM_I64_TO_F32;
            else if(from.isFloat32() && to.isWide())op=to.isUnsigned()?NARM_NUM_F32_TO_U64:NARM_NUM_F32_TO_I64;
            else failAt(where,"unsupported wide scalar conversion");
            if(!from.isWide())out_.movImm(1,0);
            out_.movImm(2,0);out_.movImm(3,0);emitNumericService(op);
        }
        if(!to.isPointer() && !to.isFloat() && !to.isWide()) {
            if(to.scalarBytes()==1u){out_.movImm(1,255);out_.bitAnd(0,1);if(!to.isUnsigned())out_.signExtendByte(0,0);}
            else if(to.scalarBytes()==2u){out_.movImm(1,65535);out_.bitAnd(0,1);if(!to.isUnsigned())out_.signExtendHalf(0,0);}
        }
    }

    void emitWideShift(const std::string& op,bool isUnsigned) {
        std::string done=newLabel("wide_shift_done"),upper=newLabel("wide_shift_upper"),
                    excess=newLabel("wide_shift_excess");
        out_.cmpImm(2,0);out_.branchIf(0,done);
        out_.cmpImm(2,64);out_.branchIf(2,excess);
        out_.cmpImm(2,32);out_.branchIf(2,upper);
        out_.movImm(4,32);out_.sub(4,4,2);
        if(op=="<<") {
            out_.movReg(3,0);out_.lsr(3,4);out_.lsl(1,2);out_.bitOr(1,3);out_.lsl(0,2);
        } else {
            out_.movReg(3,1);out_.lsl(3,4);out_.lsr(0,2);out_.bitOr(0,3);
            if(isUnsigned)out_.lsr(1,2);else out_.asr(1,2);
        }
        out_.branch(done);out_.label(upper);out_.subImm(2,32);
        if(op=="<<"){out_.movReg(1,0);out_.lsl(1,2);out_.movImm(0,0);}
        else {
            out_.movReg(0,1);if(isUnsigned){out_.lsr(0,2);out_.movImm(1,0);}
            else{out_.asr(0,2);out_.asrImm(1,1,31);}
        }
        out_.branch(done);out_.label(excess);
        if(op==">>"&&!isUnsigned){out_.asrImm(1,1,31);out_.movReg(0,1);}
        else{out_.movImm(0,0);out_.movImm(1,0);}
        out_.label(done);
    }

    NType emitWideOperation(const std::string& op,NType type,const Token& where) {
        if(type.base==BaseType::F64) {
            uint32_t code;
            if(op=="+")code=NARM_NUM_F64_ADD;else if(op=="-")code=NARM_NUM_F64_SUB;
            else if(op=="*")code=NARM_NUM_F64_MUL;else if(op=="/")code=NARM_NUM_F64_DIV;
            else if(op=="==")code=NARM_NUM_F64_EQ;else if(op=="!=")code=NARM_NUM_F64_NE;
            else if(op=="<")code=NARM_NUM_F64_LT;else if(op=="<=")code=NARM_NUM_F64_LE;
            else if(op==">")code=NARM_NUM_F64_GT;else if(op==">=")code=NARM_NUM_F64_GE;
            else failAt(where,"invalid double operator '"+op+"'");
            emitNumericService(code);return isComparisonOperator(op)?NType{BaseType::I32,0}:type;
        }
        if(op=="+"){out_.add(0,0,2);out_.addCarry(1,3);}
        else if(op=="-"){out_.sub(0,0,2);out_.subtractBorrow(1,3);}
        else if(op=="*") {
            out_.movReg(12,0);out_.multiplyLong(0,4,0,2,false);
            out_.multiplyAdd(1,1,2,4);out_.movReg(2,12);out_.multiplyAdd(1,2,3,1);
        } else if(op=="&"){out_.bitAnd(0,2);out_.bitAnd(1,3);}
        else if(op=="|"){out_.bitOr(0,2);out_.bitOr(1,3);}
        else if(op=="^"){out_.bitXor(0,2);out_.bitXor(1,3);}
        else if(op=="<<"||op==">>")emitWideShift(op,type.isUnsigned());
        else if(op=="/"||op=="%")emitNumericService(op=="/"?
            (type.isUnsigned()?NARM_NUM_U64_DIV:NARM_NUM_I64_DIV):
            (type.isUnsigned()?NARM_NUM_U64_MOD:NARM_NUM_I64_MOD));
        else if(isComparisonOperator(op)) {
            std::string low=newLabel("wide_compare_low"),yes=newLabel("wide_compare_yes"),done=newLabel("wide_compare_done");
            out_.cmpReg(1,3);out_.branchIf(0,low);
            if(op=="!=")out_.branch(yes);
            else if(op!="==")out_.branchIf(comparisonCondition(op,type.isUnsigned()),yes);
            out_.movImm(0,0);out_.branch(done);out_.label(low);
            out_.cmpReg(0,2);out_.branchIf(comparisonCondition(op,true),yes);
            out_.movImm(0,0);out_.branch(done);out_.label(yes);out_.movImm(0,1);out_.label(done);
            return {BaseType::I32,0};
        } else failAt(where,"invalid 64-bit integer operator '"+op+"'");
        return type;
    }

    NType emitWideBinary(Expr* expression,unsigned depth) {
        const std::string& op=expression->text;
        NType left=inferExpressionType(expression->lhs.get()),right=inferExpressionType(expression->rhs.get());
        if(left.isPointer()||right.isPointer()) {
            if(left.isFloat()||right.isFloat())failAt(expression->where,"cannot mix pointer and float operands");
            emitExpression(expression->lhs.get(),depth+1);storeFrame(0,spillOffset(depth));
            emitExpression(expression->rhs.get(),depth+2);out_.movReg(1,0);loadFrame(0,spillOffset(depth));
            if(!left.isPointer())left={BaseType::I32,0};if(!right.isPointer())right={BaseType::I32,0};
            return emitBinaryOperation(op,left,right,expression->where);
        }
        bool shift=op=="<<"||op==">>";
        NType common=shift?narmPromote(left):narmArithmeticType(left,right);
        NType actual=emitExpression(expression->lhs.get(),depth+1);convertValue(actual,common,expression->where);
        storePairFrame(spillOffset(depth));
        actual=emitExpression(expression->rhs.get(),depth+2);
        convertValue(actual,shift?NType{BaseType::U32,0}:common,expression->where);
        restoreLeftPair(spillOffset(depth));
        if(!common.isWide()) {out_.movReg(1,2);return emitBinaryOperation(op,common,common,expression->where);}
        return emitWideOperation(op,common,expression->where);
    }

    NType emitWideUnary(Expr* expression,NType type) {
        if(expression->text=="-") {
            if(type.isFloat()) {out_.movImm(2,0x80000000u);out_.bitXor(1,2);}
            else{out_.negate(0);out_.movImm(2,0);out_.subtractBorrow(2,1);out_.movReg(1,2);}
        } else if(expression->text=="~"&&!type.isFloat()){out_.bitNot(0);out_.bitNot(1);}
        else if(expression->text=="!"){compareWithZero(type);setBoolean(0);return {BaseType::I32,0};}
        else failAt(expression->where,"invalid wide unary operator");
        return type;
    }

    NType emitWideAssignment(Expr* expression,unsigned depth) {
        NType target=emitAddress(expression->lhs.get(),depth+1);
        if(target.isArray())failAt(expression->where,"array objects are not assignable");
        storeFrame(0,spillOffset(depth));
        NType result;
        if(expression->text=="="||expression->text.empty())result=emitExpression(expression->rhs.get(),depth+2);
        else {
            loadAt(0,0,target);
            NType rhs=inferExpressionType(expression->rhs.get());
            std::string op=expression->text.substr(0,expression->text.size()-1);
            NType common=(op=="<<"||op==">>")?narmPromote(target):narmArithmeticType(target,rhs);
            convertValue(target,common,expression->where);storePairFrame(spillOffset(depth+1));
            result=emitExpression(expression->rhs.get(),depth+3);
            convertValue(result,(op=="<<"||op==">>")?NType{BaseType::U32,0}:common,expression->where);
            restoreLeftPair(spillOffset(depth+1));
            if(common.isWide())result=emitWideOperation(op,common,expression->where);
            else{out_.movReg(1,2);result=emitBinaryOperation(op,common,common,expression->where);}
        }
        convertValue(result,target,expression->where);
        loadFrame(2,spillOffset(depth));
        if(target.isWide())storeAt(0,2,target);
        else{out_.movReg(1,0);storeAt(1,2,target);out_.movReg(0,1);}
        return target;
    }

    NType emitWideIncDec(Expr* expression,unsigned depth) {
        NType type=emitAddress(expression->lhs.get(),depth+1);storeFrame(0,spillOffset(depth));
        loadAt(0,0,type);if(expression->postfix)storePairFrame(spillOffset(depth+1));
        out_.movImm(2,type.isFloat()?0u:1u);out_.movImm(3,type.isFloat()?0x3ff00000u:0u);
        emitWideOperation(expression->text=="++"?"+":"-",type,expression->where);
        loadFrame(2,spillOffset(depth));storeAt(0,2,type);
        if(expression->postfix)loadPairFrame(spillOffset(depth+1));return type;
    }

    void emitWideBitfieldExtract(const NType& type) {
        if(type.bitOffset){out_.movImm(2,type.bitOffset);emitWideShift(">>",true);}
        if(type.bitWidth<64u) {
            unsigned amount=64u-type.bitWidth;out_.movImm(2,amount);emitWideShift("<<",true);
            out_.movImm(2,amount);emitWideShift(">>",type.isUnsigned());
        }
    }

    void emitWideBitfieldStore(unsigned address,const NType& type) {
        out_.adjustSp(16,true);out_.movReg(4,13);out_.store(address,4);
        uint64_t mask=(type.bitWidth==64?UINT64_MAX:(UINT64_C(1)<<type.bitWidth)-1u)<<type.bitOffset;
        if(type.bitOffset){out_.movImm(2,type.bitOffset);emitWideShift("<<",true);}
        out_.movImm(2,(uint32_t)mask);out_.bitAnd(0,2);
        out_.movImm(2,(uint32_t)(mask>>32));out_.bitAnd(1,2);
        out_.movReg(4,13);out_.store(0,4,4);out_.store(1,4,8);out_.load(2,4);
        out_.load(0,2);out_.load(1,2,4);
        out_.movImm(3,(uint32_t)~mask);out_.bitAnd(0,3);
        out_.movImm(3,(uint32_t)(~mask>>32));out_.bitAnd(1,3);
        out_.load(3,4,4);out_.bitOr(0,3);out_.load(3,4,8);out_.bitOr(1,3);
        out_.store(0,2);out_.store(1,2,4);out_.adjustSp(16,false);
        emitWideBitfieldExtract(type);
    }
