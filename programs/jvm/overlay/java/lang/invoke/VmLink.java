package java.lang.invoke;
/** What the VM asks for when it first meets a method handle, a method type or a call site. */
final class VmLink {
    private VmLink() {}
    private static native int tag(Class<?> c, int cp);
    private static native int word(Class<?> c, int cp);
    private static native String text(Class<?> c, int cp);
    @LambdaForm.Hidden private static native Class<?> classAt(Class<?> c, int cp);
    private static native int boot(Class<?> c, int index, int k);
    @LambdaForm.Hidden private static MethodType type(Class<?> c, String d) {
        try { return MethodType.fromMethodDescriptorString(d, c.getClassLoader()); }
        catch (TypeNotPresentException e) { throw (Error) new NoClassDefFoundError(e.typeName().replace('.', '/')).initCause(e.getCause()); }
    }
    private static long two(Class<?> c, int cp) { return (word(c, cp) & 0xffffffffL) | (long) word(c, cp + 1) << 32; }
    @LambdaForm.Hidden static Object constant(Class<?> c, int cp) {
        switch (tag(c, cp)) {
            case 3: return word(c, cp);
            case 4: return Float.intBitsToFloat(word(c, cp));
            case 5: return two(c, cp);
            case 6: return Double.longBitsToDouble(two(c, cp));
            case 7: return classAt(c, cp);
            case 8: return text(c, cp).intern();
            case 16: return type(c, text(c, cp));
            case 15: {
                int h = word(c, cp), kind = h >>> 16, v = word(c, h & 0xffff), nt = word(c, v & 0xffff);
                String d = text(c, nt & 0xffff);
                return MethodHandleNatives.linkMethodHandleConstant(c, kind, classAt(c, v >>> 16), text(c, nt >>> 16), kind <= 4 ? type(c, "()" + d).returnType() : type(c, d));
            }
        }
        throw new InternalError("constant " + tag(c, cp));
    }
    /** The method that a call site runs from then on; what it takes as its last argument goes into appendix. */
    @LambdaForm.Hidden static MemberName call(Class<?> c, int cp, boolean dynamic, Object[] appendix) {
        int v = word(c, cp), nt = word(c, v & 0xffff);
        String name = text(c, nt >>> 16);
        if (!dynamic) return MethodHandleNatives.linkMethod(c, 5, MethodHandle.class, name, type(c, text(c, nt & 0xffff)), appendix);
        try {
            int b = v >>> 16, n = boot(c, b, 1);
            Object handle = constant(c, boot(c, b, 0));
            MethodType type = type(c, text(c, nt & 0xffff));
            Object[] more = new Object[n];
            for (int i = 0; i < n; ++i) more[i] = constant(c, boot(c, b, 2 + i));
            return MethodHandleNatives.linkCallSite(c, handle, name, type, n == 0 ? null : n == 1 ? more[0] : more, appendix);
        } catch (BootstrapMethodError e) {
            throw e;
        } catch (LinkageError e) {
            throw new BootstrapMethodError(e);
        }
    }
}
