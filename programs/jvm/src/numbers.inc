// Shared between interpreter labels and the Thumb compiler's math helper.
NUMBER(IDIV) if (!sp[-1]) goto by_zero; sp[-2] = sp[-1] == 0xffffffff ? 0u - sp[-2] : (uint32_t)((int32_t)sp[-2] / (int32_t)sp[-1]); --sp; FINISH();
NUMBER(IREM) if (!sp[-1]) goto by_zero; sp[-2] = sp[-1] == 0xffffffff ? 0 : (uint32_t)((int32_t)sp[-2] % (int32_t)sp[-1]); --sp; FINISH();
#define LONG_SHIFT(name, expression) NUMBER(name) { uint64_t a = get64(sp - 3); uint32_t b = sp[-1] & 63; set64(sp - 3, (uint64_t)(expression)); --sp; FINISH(); }
    LONG_SHIFT(LSHL, a << b) LONG_SHIFT(LSHR, (int64_t)a >> b) LONG_SHIFT(LUSHR, a >> b)
NUMBER(LDIV) if (!(sp[-1] | sp[-2])) goto by_zero; { uint64_t a = get64(sp - 4), b = get64(sp - 2); set64(sp - 4, b == ~(uint64_t)0 ? 0 - a : (uint64_t)((int64_t)a / (int64_t)b)); } sp -= 2; FINISH();
NUMBER(LREM) if (!(sp[-1] | sp[-2])) goto by_zero; { uint64_t a = get64(sp - 4), b = get64(sp - 2); set64(sp - 4, b == ~(uint64_t)0 ? 0 : (uint64_t)((int64_t)a % (int64_t)b)); } sp -= 2; FINISH();
NUMBER(LNEG) set64(sp - 2, 0 - get64(sp - 2)); FINISH();
NUMBER(FNEG) sp[-1] ^= 0x80000000u; FINISH();
#define DOUBLE2(name, expression) NUMBER(name) { double a = getd(sp - 4), b = getd(sp - 2); setd(sp - 4, expression); sp -= 2; FINISH(); }
    DOUBLE2(DADD, a + b) DOUBLE2(DSUB, a - b) DOUBLE2(DMUL, a * b) DOUBLE2(DDIV, a / b) DOUBLE2(DREM, exact_fmod(a, b))
NUMBER(DNEG) sp[-1] ^= 0x80000000u; FINISH();
NUMBER(I2F) setf(sp - 1, (float)(int32_t)sp[-1]); FINISH();
NUMBER(I2D) setd(sp - 1, (int32_t)sp[-1]); ++sp; FINISH();
NUMBER(L2F) setf(sp - 2, (float)(int64_t)get64(sp - 2)); --sp; FINISH();
NUMBER(L2D) setd(sp - 2, (double)(int64_t)get64(sp - 2)); FINISH();
NUMBER(F2I) sp[-1] = (uint32_t)to_intf(getf(sp - 1)); FINISH();
NUMBER(F2L) set64(sp - 1, (uint64_t)to_longf(getf(sp - 1))); ++sp; FINISH();
NUMBER(F2D) setd(sp - 1, getf(sp - 1)); ++sp; FINISH();
NUMBER(D2I) sp[-2] = (uint32_t)to_int(getd(sp - 2)); --sp; FINISH();
NUMBER(D2L) set64(sp - 2, (uint64_t)to_long(getd(sp - 2))); FINISH();
NUMBER(D2F) setf(sp - 2, (float)getd(sp - 2)); --sp; FINISH();
NUMBER(LCMP) { int64_t a = (int64_t)get64(sp - 4), b = (int64_t)get64(sp - 2); sp[-4] = (uint32_t)((a > b) - (a < b)); sp -= 3; FINISH(); }
NUMBER(FCMPL) { float a = getf(sp - 2), b = getf(sp - 1); sp[-2] = a > b ? 1 : a == b ? 0 : 0xffffffff; --sp; FINISH(); }
NUMBER(FCMPG) { float a = getf(sp - 2), b = getf(sp - 1); sp[-2] = a < b ? 0xffffffff : a == b ? 0 : 1; --sp; FINISH(); }
NUMBER(DCMPL) { double a = getd(sp - 4), b = getd(sp - 2); sp[-4] = a > b ? 1 : a == b ? 0 : 0xffffffff; sp -= 3; FINISH(); }
NUMBER(DCMPG) { double a = getd(sp - 4), b = getd(sp - 2); sp[-4] = a < b ? 0xffffffff : a == b ? 0 : 1; sp -= 3; FINISH(); }
NUMBER(FREM) setf(sp - 2, exact_fmodf(getf(sp - 2), getf(sp - 1))); --sp; FINISH();
#undef DOUBLE2
#undef LONG_SHIFT
