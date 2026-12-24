// Shared typed constant evaluation. Bit patterns stay 64-bit throughout;
// narrowing happens only at the requested C conversion or arithmetic width.
static NType narmPromote(NType t) {
    if (!t.isPointer() && !t.isArray() && !t.isFloat() && t.scalarBytes() < 4u)
        return {BaseType::I32, 0};
    return t;
}
static NType narmArithmeticType(NType a, NType b) {
    a=narmPromote(a); b=narmPromote(b);
    if (a.isPointer()) return a;
    if (b.isPointer()) return b;
    if (a.base==BaseType::F64 || b.base==BaseType::F64) return {BaseType::F64,0};
    if (a.isFloat() || b.isFloat()) return {BaseType::F32,0};
    if (a.base==BaseType::U64 || b.base==BaseType::U64) return {BaseType::U64,0};
    if (a.base==BaseType::I64 || b.base==BaseType::I64) return {BaseType::I64,0};
    return {(a.isUnsigned() || b.isUnsigned())?BaseType::U32:BaseType::I32,0};
}
static uint64_t narmWidthMask(NType t) { return t.isWide()?UINT64_MAX:UINT64_C(0xffffffff); }
static double narmConstantNumber(uint64_t bits, NType t) {
    if (t.base==BaseType::F64 && !t.isPointer()) {
        double v; std::memcpy(&v,&bits,8); return v;
    }
    if (t.isFloat32()) {uint32_t w=(uint32_t)bits;float v;std::memcpy(&v,&w,4);return v;}
    if (t.isWide()) return t.isUnsigned()?(double)bits:(double)(int64_t)bits;
    return t.isUnsigned()?(double)(uint32_t)bits:(double)(int32_t)bits;
}
static bool narmConvertConstant(uint64_t input,NType from,NType to,uint64_t& result) {
    if (to.isArray() || to.isVoid() || to.base==BaseType::Struct || to.base==BaseType::Union) return false;
    if ((from.isPointer() && to.isFloat()) || (from.isFloat() && to.isPointer())) return false;
    if (to.isFloat()) {
        if (to.base==BaseType::F64) {
            double v=narmConstantNumber(input,from); std::memcpy(&result,&v,8);
        } else {
            // Convert integers directly to float, avoiding a binary64 rounding
            // step for the 64-bit integer -> binary32 case.
            float v=from.isFloat()?(float)narmConstantNumber(input,from):
                from.isWide()?(from.isUnsigned()?(float)input:(float)(int64_t)input):
                from.isUnsigned()?(float)(uint32_t)input:(float)(int32_t)input;
            uint32_t w;std::memcpy(&w,&v,4);result=w;
        }
        return true;
    }
    if (from.isFloat()) {
        double v=narmConstantNumber(input,from);
        if (!std::isfinite(v)) return false;
        if (to.isWide()) {
            if (to.isUnsigned()) {if(v<0.0 || v>=18446744073709551616.0)return false;result=(uint64_t)v;}
            else {if(v < -9223372036854775808.0 || v>=9223372036854775808.0)return false;result=(uint64_t)(int64_t)v;}
        } else {
            if (to.isUnsigned()) {if(v<0.0 || v>=4294967296.0)return false;result=(uint32_t)v;}
            else {if(v < -2147483648.0 || v>=2147483648.0)return false;result=(uint32_t)(int32_t)v;}
        }
    } else {
        result=from.isWide()?input:from.isUnsigned()?(uint32_t)input:(uint64_t)(int64_t)(int32_t)input;
    }
    if (!to.isWide()) result=(uint32_t)result;
    if (!to.isPointer() && to.scalarBytes()==1u) result=to.isUnsigned()?(uint8_t)result:(uint32_t)(int32_t)(int8_t)result;
    if (!to.isPointer() && to.scalarBytes()==2u) result=to.isUnsigned()?(uint16_t)result:(uint32_t)(int32_t)(int16_t)result;
    return true;
}
struct NarmConstant {uint64_t bits=0;NType type;};
static NType narmConditionalType(const NType& x, const NType& y) {
    if (sameNType(x,y)) return x;
    if (x.isFloat() || y.isFloat()) return narmArithmeticType(x,y);
    if (x.isPointer()) return x;
    if (y.isPointer()) return y;
    return narmArithmeticType(x,y);
}
// While the optimizer folds expressions, a conditional is only constant when
// both arms are: its value has the arms' common C type (1 ? 16 : 7u is
// unsigned), which this type-free evaluator cannot know for a variable arm.
static bool narmStrictConditionals = false;
static bool narmConstantTruth(const NarmConstant& c) {
    return c.type.isFloat()?narmConstantNumber(c.bits,c.type)!=0.0:c.bits!=0;
}
static bool narmEvaluateConstant(const Expr* e,NarmConstant& out) {
    if (!e) return false;
    if (e->kind==ExprKind::Constant) {out={e->value,e->type};return true;}
    NarmConstant a,b;
    if (!narmEvaluateConstant(e->lhs.get(),a)) return false;
    if (e->kind==ExprKind::Conditional) {
        NarmConstant t,f;
        const bool tc=narmEvaluateConstant(e->rhs.get(),t), fc=narmEvaluateConstant(e->third.get(),f);
        const bool take=narmConstantTruth(a);
        if (tc && fc) {
            const NarmConstant& chosen=take?t:f;
            out.type=narmConditionalType(t.type,f.type);
            return narmConvertConstant(chosen.bits,chosen.type,out.type,out.bits);
        }
        if (narmStrictConditionals) return false;
        if (take ? !tc : !fc) return false;
        out=take?t:f;
        return true;
    }
    if (e->kind==ExprKind::Cast) {
        out.type=e->type;return narmConvertConstant(a.bits,a.type,e->type,out.bits);
    }
    const std::string& op=e->text;
    if (e->kind==ExprKind::Unary) {
        out=a;
        if (op=="!") {out={uint64_t(!narmConstantTruth(a)),{BaseType::I32,0}};return true;}
        if (op!="+" && op!="-" && op!="~") return false;
        out.type=narmPromote(a.type);
        if (a.type.isFloat()) {
            if (op=="~")return false;
            if(op=="-")out.bits^=a.type.isWide()?UINT64_C(0x8000000000000000):UINT64_C(0x80000000);
        } else if(op=="-")out.bits=(0-a.bits)&narmWidthMask(out.type);
        else if(op=="~")out.bits=(~a.bits)&narmWidthMask(out.type);
        return true;
    }
    if (e->kind!=ExprKind::Binary) return false;
    if (op=="&&" && !narmConstantTruth(a)) {out={0,{BaseType::I32,0}};return true;}
    if (op=="||" && narmConstantTruth(a)) {out={1,{BaseType::I32,0}};return true;}
    if (!narmEvaluateConstant(e->rhs.get(),b)) return false;
    if (op=="&&" || op=="||") {
        out={uint64_t(op=="&&"?(narmConstantTruth(a)&&narmConstantTruth(b)):(narmConstantTruth(a)||narmConstantTruth(b))),{BaseType::I32,0}};
        return true;
    }
    bool comparison=op=="=="||op=="!="||op=="<"||op=="<="||op==">"||op==">=";
    bool shift=op=="<<"||op==">>";
    NType common=shift?narmPromote(a.type):narmArithmeticType(a.type,b.type);
    if (common.isPointer()) return false;
    uint64_t x,y;
    if (!narmConvertConstant(a.bits,a.type,common,x) || !narmConvertConstant(b.bits,b.type,shift?narmPromote(b.type):common,y))return false;
    out.type=comparison?NType{BaseType::I32,0}:common;
    if (common.isFloat()) {
        double l=narmConstantNumber(x,common),r=narmConstantNumber(y,common),v;
        if (op=="==")out.bits=l==r;else if(op=="!=")out.bits=l!=r;
        else if(op=="<")out.bits=l<r;else if(op=="<=")out.bits=l<=r;
        else if(op==">")out.bits=l>r;else if(op==">=")out.bits=l>=r;
        else {
            if (common.isFloat32()) {
                float lf=(float)l,rf=(float)r,f;
                if(op=="+")f=lf+rf;else if(op=="-")f=lf-rf;else if(op=="*")f=lf*rf;else if(op=="/")f=lf/rf;else return false;
                uint32_t w;std::memcpy(&w,&f,4);out.bits=w;return true;
            }
            if(op=="+")v=l+r;else if(op=="-")v=l-r;else if(op=="*")v=l*r;else if(op=="/")v=l/r;else return false;
            std::memcpy(&out.bits,&v,8);
        }
        return true;
    }
    int64_t sx=common.isWide()?(int64_t)x:(int32_t)x;
    int64_t sy=common.isWide()?(int64_t)y:(int32_t)y;
    if(op=="+")out.bits=x+y;else if(op=="-")out.bits=x-y;else if(op=="*")out.bits=x*y;
    else if(op=="&")out.bits=x&y;else if(op=="|")out.bits=x|y;else if(op=="^")out.bits=x^y;
    else if(shift) {
        if(y>=(common.isWide()?64u:32u))return false;
        out.bits=op=="<<"?x<<y:common.isUnsigned()?x>>y:(uint64_t)(sx>>y);
    } else if(op=="/"||op=="%") {
        if(!y)return false;
        if(common.isUnsigned())out.bits=op=="/"?x/y:x%y;
        else if(sx==INT64_MIN && sy==-1)out.bits=op=="/"?(uint64_t)INT64_MIN:0;
        else out.bits=op=="/"?(uint64_t)(sx/sy):(uint64_t)(sx%sy);
    } else if(op=="==")out.bits=x==y;else if(op=="!=")out.bits=x!=y;
    else if(op=="<")out.bits=common.isUnsigned()?x<y:sx<sy;
    else if(op=="<=")out.bits=common.isUnsigned()?x<=y:sx<=sy;
    else if(op==">")out.bits=common.isUnsigned()?x>y:sx>sy;
    else if(op==">=")out.bits=common.isUnsigned()?x>=y:sx>=sy;else return false;
    out.bits&=narmWidthMask(out.type);return true;
}
