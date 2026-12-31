// The internal instructions: OP(name, units of 16 bits, words taken from the stack, words put there).
// Taken and put: 'i' a word without a reference, 'a' a reference. '?' is handled by name in refmap.c.
// Unit 0 holds the opcode in its low byte and a small operand in its high byte (called x below).
OP(NOP, 1, "", "")
OP(PAGE_END, 1, "", "?")            // continue at the start of the next page
OP(COUNT, 1, "", "")                // x: original opcode; only with -Xcount
OP(ICONST8, 1, "", "i")             // x: signed value
OP(ICONST16, 2, "", "i")
OP(ICONST32, 3, "", "i")
OP(ACONST_NULL, 1, "", "a")
OP(LCONST8, 1, "", "ii")            // x: signed value
OP(LCONST64, 5, "", "ii")
OP(LDC_STRING, 4, "", "a")          // constant pool index, then room for the resolved value; so are all below with 4 units
OP(LDC_CLASS, 4, "", "a")
OP(LDC_REF, 4, "", "a")             // resolved
OP(LDC_OTHER, 4, "", "a")           // method handles and types: not supported yet
OP(ILOAD, 1, "", "i")               // x: local variable
OP(LLOAD, 1, "", "ii")
OP(ALOAD, 1, "", "?")
OP(ISTORE, 1, "i", "?")
OP(LSTORE, 1, "ii", "?")
OP(ASTORE, 1, "?", "?")
OP(ILOAD_W, 2, "", "i")
OP(LLOAD_W, 2, "", "ii")
OP(ALOAD_W, 2, "", "?")
OP(ISTORE_W, 2, "i", "?")
OP(LSTORE_W, 2, "ii", "?")
OP(ASTORE_W, 2, "?", "?")
OP(IINC, 2, "", "")
OP(IINC_W, 3, "", "")
OP(IALOAD, 1, "ai", "i")
OP(LALOAD, 1, "ai", "ii")
OP(AALOAD, 1, "ai", "a")
OP(BALOAD, 1, "ai", "i")
OP(CALOAD, 1, "ai", "i")
OP(SALOAD, 1, "ai", "i")
OP(IASTORE, 1, "aii", "")
OP(LASTORE, 1, "aiii", "")
OP(AASTORE, 1, "aia", "")
OP(BASTORE, 1, "aii", "")
OP(CASTORE, 1, "aii", "")
OP(POP, 1, "?", "?")
OP(POP2, 1, "?", "?")
OP(DUP, 1, "?", "?")
OP(DUP_X1, 1, "?", "?")
OP(DUP_X2, 1, "?", "?")
OP(DUP2, 1, "?", "?")
OP(DUP2_X1, 1, "?", "?")
OP(DUP2_X2, 1, "?", "?")
OP(SWAP, 1, "?", "?")
#define ARITH(t, w) OP(t##ADD, 1, w w, w) OP(t##SUB, 1, w w, w) OP(t##MUL, 1, w w, w) OP(t##DIV, 1, w w, w) OP(t##REM, 1, w w, w) OP(t##NEG, 1, w, w)
#define BITS(t, w) OP(t##SHL, 1, w "i", w) OP(t##SHR, 1, w "i", w) OP(t##USHR, 1, w "i", w) OP(t##AND, 1, w w, w) OP(t##OR, 1, w w, w) OP(t##XOR, 1, w w, w)
ARITH(I, "i") ARITH(L, "ii") ARITH(F, "i") ARITH(D, "ii") BITS(I, "i") BITS(L, "ii")
#undef ARITH
#undef BITS
OP(I2L, 1, "i", "ii") OP(I2F, 1, "i", "i") OP(I2D, 1, "i", "ii")
OP(L2I, 1, "ii", "i") OP(L2F, 1, "ii", "i") OP(L2D, 1, "ii", "ii")
OP(F2I, 1, "i", "i") OP(F2L, 1, "i", "ii") OP(F2D, 1, "i", "ii")
OP(D2I, 1, "ii", "i") OP(D2L, 1, "ii", "ii") OP(D2F, 1, "ii", "i")
OP(I2B, 1, "i", "i") OP(I2C, 1, "i", "i") OP(I2S, 1, "i", "i")
OP(LCMP, 1, "iiii", "i") OP(FCMPL, 1, "ii", "i") OP(FCMPG, 1, "ii", "i") OP(DCMPL, 1, "iiii", "i") OP(DCMPG, 1, "iiii", "i")
// Jumps: the target's unit number in the next two units.
OP(IFEQ, 3, "i", "") OP(IFNE, 3, "i", "") OP(IFLT, 3, "i", "") OP(IFGE, 3, "i", "") OP(IFGT, 3, "i", "") OP(IFLE, 3, "i", "")
OP(IF_ICMPEQ, 3, "ii", "") OP(IF_ICMPNE, 3, "ii", "") OP(IF_ICMPLT, 3, "ii", "") OP(IF_ICMPGE, 3, "ii", "") OP(IF_ICMPGT, 3, "ii", "") OP(IF_ICMPLE, 3, "ii", "")
OP(IF_ACMPEQ, 3, "aa", "") OP(IF_ACMPNE, 3, "aa", "") OP(IFNULL, 3, "a", "") OP(IFNONNULL, 3, "a", "")
OP(GOTO, 3, "", "")
OP(TABLESWITCH, 3, "i", "")         // address of {default, low, high, targets ...}
OP(LOOKUPSWITCH, 3, "i", "")        // address of {default, pairs, {key, target} ...}
OP(IRETURN, 1, "i", "") OP(LRETURN, 1, "ii", "") OP(ARETURN, 1, "a", "") OP(RETURN, 1, "", "")
OP(RETURN_OBJECT, 1, "", "")        // the end of Object's constructor: finalizable objects are registered here
// x: the field's type letter. First the unresolved form, then the resolved ones by size.
OP(GETSTATIC, 4, "", "?") OP(GETSTATIC_4, 4, "", "?") OP(GETSTATIC_8, 4, "", "?") OP(GETSTATIC_B, 4, "", "?") OP(GETSTATIC_C, 4, "", "?") OP(GETSTATIC_S, 4, "", "?")
OP(PUTSTATIC, 4, "?", "") OP(PUTSTATIC_4, 4, "?", "") OP(PUTSTATIC_8, 4, "?", "") OP(PUTSTATIC_B, 4, "?", "") OP(PUTSTATIC_C, 4, "?", "") OP(PUTSTATIC_A, 4, "?", "")
OP(GETFIELD, 3, "a", "?") OP(GETFIELD_4, 3, "a", "?") OP(GETFIELD_8, 3, "a", "?") OP(GETFIELD_B, 3, "a", "?") OP(GETFIELD_C, 3, "a", "?") OP(GETFIELD_S, 3, "a", "?")
OP(PUTFIELD, 3, "?", "") OP(PUTFIELD_4, 3, "?", "") OP(PUTFIELD_8, 3, "?", "") OP(PUTFIELD_B, 3, "?", "") OP(PUTFIELD_C, 3, "?", "") OP(PUTFIELD_A, 3, "?", "")
// x: words of arguments, receiver included.
OP(INVOKEVIRTUAL, 4, "?", "?") OP(INVOKESPECIAL, 4, "?", "?") OP(INVOKESTATIC, 4, "?", "?") OP(INVOKEINTERFACE, 4, "?", "?") OP(INVOKEDYNAMIC, 4, "?", "?")
OP(CALL_VIRTUAL, 4, "?", "?") OP(CALL_DIRECT, 4, "?", "?") OP(CALL_STATIC, 4, "?", "?")
// Method handles (handles.h): a site not linked yet, a linked one, a handle's own code, the method that a MemberName stands for.
OP(LINK_INVOKE, 4, "?", "?") OP(LINK_DYNAMIC, 4, "?", "?") OP(CALL_SITE, 4, "?", "?") OP(CALL_BASIC, 4, "?", "?") OP(LINK_TO, 4, "?", "?")
OP(CALL_INTERFACE, 4, "?", "?")
OP(NEW, 4, "", "a") OP(NEW_OBJECT, 4, "", "a")
OP(NEWARRAY, 1, "i", "a")           // x: the type's code
OP(ANEWARRAY, 4, "i", "a") OP(NEW_REFS, 4, "i", "a")
OP(MULTIANEWARRAY, 4, "?", "a")     // x: dimensions
OP(ARRAYLENGTH, 1, "a", "i")
OP(ATHROW, 1, "a", "")
OP(CHECKCAST, 4, "a", "a") OP(CAST_TO, 4, "a", "a")
OP(INSTANCEOF, 4, "a", "i") OP(IS_A, 4, "a", "i")
OP(MONITORENTER, 1, "a", "") OP(MONITOREXIT, 1, "a", "")
