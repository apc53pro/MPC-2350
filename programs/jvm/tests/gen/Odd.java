import jdk.internal.org.objectweb.asm.*;
import java.nio.file.*;

/** Writes classes with code that javac never makes. They print through T. */
public class Odd implements Opcodes {
    static ClassWriter w;
    static MethodVisitor m;
    static String name;
    static void begin(String n) { name = n; w = new ClassWriter(0); w.visit(V1_5, ACC_PUBLIC, n, null, "java/lang/Object", null); method("main", "([Ljava/lang/String;)V"); }
    static void method(String n, String desc) { m = w.visitMethod(ACC_PUBLIC | ACC_STATIC, n, desc, null, null); m.visitCode(); }
    static void done() { m.visitInsn(RETURN); m.visitMaxs(40, 400); m.visitEnd(); }
    static void write(String folder) throws Exception { done(); w.visitEnd(); Files.write(Paths.get(folder, name + ".class"), w.toByteArray()); }
    static void op(int... codes) { for (int c : codes) m.visitInsn(c); }
    static void number(int v) { m.visitLdcInsn(v); }
    static void longs(long v) { m.visitLdcInsn(v); }
    static void text(String v) { m.visitLdcInsn(v); }
    static void fresh(String v) { m.visitTypeInsn(NEW, "java/lang/String"); op(DUP); text(v); m.visitMethodInsn(INVOKESPECIAL, "java/lang/String", "<init>", "(Ljava/lang/String;)V", false); }
    static void print(String types) { for (char c : types.toCharArray()) { m.visitMethodInsn(INVOKESTATIC, "T", String.valueOf(Character.toLowerCase(c)), c == 'S' ? "(Ljava/lang/String;)V" : "(" + (c == 'l' ? 'J' : Character.toUpperCase(c)) + ")V", false); garbage(); } }
    static void garbage() { number(20); m.visitIntInsn(NEWARRAY, T_INT); op(POP); }
    static void jump(int op, Label l) { m.visitJumpInsn(op, l); }
    static void at(Label l) { m.visitLabel(l); }

    static void stack(String folder) throws Exception {
        begin("OddStack");
        number(1); number(2); op(NOP, SWAP, NOP); print("ii");
        number(1); op(DUP); print("ii");
        number(1); number(2); op(DUP_X1); print("iii");
        number(1); number(2); number(3); op(DUP_X2); print("iiii");
        longs(10); number(2); op(DUP_X2); print("ili");
        number(1); number(2); op(DUP2); print("iiii");
        longs(11); op(DUP2); print("ll");
        number(1); number(2); number(3); op(DUP2_X1); print("iiiii");
        number(1); longs(12); op(DUP2_X1); print("lil");
        number(1); number(2); number(3); number(4); op(DUP2_X2); print("iiiiii");
        number(1); number(2); longs(13); op(DUP2_X2); print("liil");
        longs(14); number(3); number(4); op(DUP2_X2); print("iilii");
        longs(15); longs(16); op(DUP2_X2); print("lll");
        number(1); number(2); number(3); op(POP2); print("i"); number(1); longs(5); op(POP2); print("i"); number(1); number(2); op(POP); print("i");
        // The same with references, and collections while they are only on the stack
        fresh("a"); number(1); op(SWAP); garbage(); print("Si");
        fresh("b"); fresh("c"); op(DUP_X1); garbage(); print("SSS");
        fresh("d"); number(2); fresh("e"); op(DUP_X2); garbage(); print("SiSS");
        longs(17); fresh("f"); op(DUP_X2); garbage(); print("SlS");
        number(5); fresh("g"); op(DUP2); garbage(); print("SiSi");
        fresh("h"); longs(18); op(DUP2_X1); garbage(); print("lSl");
        fresh("i"); fresh("j"); number(6); op(DUP2_X1); garbage(); print("iSSiS");
        fresh("k"); number(7); fresh("l"); fresh("m"); op(DUP2_X2); garbage(); print("SSiSSS");
        fresh("n"); fresh("o"); longs(19); op(DUP2_X2); garbage(); print("lSSl");
        longs(20); fresh("p"); number(8); op(DUP2_X2); garbage(); print("iSliS");
        m.visitLdcInsn(1.5f); m.visitLdcInsn(2.5); op(DUP2_X1); print("dfd"); op(ACONST_NULL, DUP, POP, POP);
        write(folder);
    }
    static void wide(String folder) throws Exception {
        begin("OddWide");
        int[][] all = {{ISTORE, ILOAD, 300}, {LSTORE, LLOAD, 301}, {FSTORE, FLOAD, 303}, {DSTORE, DLOAD, 304}, {ASTORE, ALOAD, 306}};
        number(-7); m.visitVarInsn(ISTORE, 300); longs(1L << 40); m.visitVarInsn(LSTORE, 301); m.visitLdcInsn(0.5f); m.visitVarInsn(FSTORE, 303); m.visitLdcInsn(-0.25); m.visitVarInsn(DSTORE, 304); fresh("wide"); m.visitVarInsn(ASTORE, 306);
        garbage(); for (int[] v : all) { m.visitVarInsn(v[1], v[2]); print(v[0] == ISTORE ? "i" : v[0] == LSTORE ? "l" : v[0] == FSTORE ? "f" : v[0] == DSTORE ? "d" : "S"); }
        for (int by : new int[]{1, -128, 127, 128, -129, 32767, -32768}) { m.visitIincInsn(300, by); m.visitVarInsn(ILOAD, 300); print("i"); }
        number(3); m.visitVarInsn(ISTORE, 5); for (int by : new int[]{1, -128, 127, 1000, -32768}) { m.visitIincInsn(5, by); m.visitVarInsn(ILOAD, 5); print("i"); }
        Label sub = new Label(), end = new Label(); jump(JSR, sub); text("back"); print("S"); jump(GOTO, end);
        at(sub); m.visitVarInsn(ASTORE, 350); text("in"); print("S"); m.visitVarInsn(RET, 350); at(end);
        write(folder);
    }
    static void subroutines(String folder) throws Exception {
        begin("OddJsr");
        Label outer = new Label(), inner = new Label(), last = new Label(), leave = new Label(), end = new Label(), from = new Label(), to = new Label(), handler = new Label(), after = new Label(), out = new Label();
        // Local 1 is an int for the first caller, a reference for the second, a long for the third
        number(41); m.visitVarInsn(ISTORE, 1); jump(JSR, outer); m.visitVarInsn(ILOAD, 1); print("i");
        fresh("kept"); m.visitVarInsn(ASTORE, 1); jump(JSR, outer); m.visitVarInsn(ALOAD, 1); print("S");
        longs(1L << 35); m.visitVarInsn(LSTORE, 1); jump(JSR, outer); m.visitVarInsn(LLOAD, 1); print("l");
        // With something below the return address on the stack
        fresh("under"); m.visitVarInsn(ASTORE, 1); jump(JSR, last); m.visitVarInsn(ALOAD, 1); print("S");
        // As old compilers made "finally": the handler and the normal way share the subroutine
        for (int round = 0; round < 1; ++round) {
            number(0); m.visitVarInsn(ISTORE, 7);
            at(from); m.visitIincInsn(7, 1); number(10); number(2); m.visitVarInsn(ILOAD, 7); op(ISUB, IDIV); print("i"); jump(JSR, last); at(to); jump(GOTO, from);
            at(handler); m.visitVarInsn(ASTORE, 8); jump(JSR, last); m.visitVarInsn(ALOAD, 8); m.visitMethodInsn(INVOKEVIRTUAL, "java/lang/Throwable", "getMessage", "()Ljava/lang/String;", false); print("S"); jump(GOTO, after);
        }
        at(after); jump(JSR, leave); text("never"); print("S");
        // outer calls inner twice
        at(outer); m.visitVarInsn(ASTORE, 3); text("outer"); print("S"); jump(JSR, inner); garbage(); jump(JSR, inner); m.visitVarInsn(RET, 3);
        at(inner); m.visitVarInsn(ASTORE, 4); garbage(); text("inner"); print("S"); m.visitVarInsn(RET, 4);
        at(last); m.visitVarInsn(ASTORE, 4); garbage(); text("last"); print("S"); m.visitVarInsn(RET, 4);
        // leaves without returning
        at(leave); op(POP); text("left"); print("S"); jump(GOTO, end); at(end);
        m.visitTryCatchBlock(from, to, handler, "java/lang/ArithmeticException");
        write(folder);
    }
    static void big(String folder) throws Exception {
        begin("OddBig");
        Label sub = new Label(), top = new Label(), first = new Label(), over = new Label();
        number(0); m.visitVarInsn(ISTORE, 1); number(0); m.visitVarInsn(ISTORE, 2); fresh("held"); m.visitVarInsn(ASTORE, 5); jump(GOTO, top);
        at(sub); m.visitVarInsn(ASTORE, 3); m.visitIincInsn(2, 1000); garbage(); m.visitVarInsn(RET, 3);
        at(top); for (int i = 0; i < 10900; ++i) { m.visitIincInsn(2, i % 5); if (i % 1000 == 0) garbage(); m.visitVarInsn(ILOAD, 2); op(I2B, POP); }
        jump(JSR, sub); m.visitIincInsn(1, 1); m.visitVarInsn(ILOAD, 1); number(2); jump(IF_ICMPGE, over); jump(GOTO, top);
        at(over); m.visitVarInsn(ILOAD, 2); print("i"); m.visitVarInsn(ALOAD, 5); print("S"); op(ICONST_0, ICONST_0, IDIV, POP);
        write(folder);
    }
    static void code(String folder) throws Exception {      // jumps far ahead: ASM needs jumps with four bytes there
        begin("OddFar");
        Label far = new Label(), sub = new Label(), back = new Label();
        op(ICONST_0); jump(IFEQ, far); at(back); text("back"); print("S"); jump(JSR, sub); op(RETURN);
        for (int i = 0; i < 9000; ++i) op(ICONST_1, ICONST_2, IADD, POP);
        at(far); text("far"); print("S"); jump(GOTO, back); at(sub); m.visitVarInsn(ASTORE, 2); text("sub"); print("S"); m.visitVarInsn(RET, 2);
        write(folder);
    }
    // Sites$Code, for tests/java/Sites.java
    static final String LOOKUP = "(Ljava/lang/invoke/MethodHandles$Lookup;Ljava/lang/String;Ljava/lang/invoke/MethodType;", SITE = ")Ljava/lang/invoke/CallSite;", OBJECT = "Ljava/lang/Object;";
    static Handle boot(String n, String more) { return new Handle(H_INVOKESTATIC, "Sites", n, LOOKUP + more + SITE); }
    static void dynamic(String n, String desc, Handle boot, Object... more) { m.visitInvokeDynamicInsn(n, desc, boot, more); }
    static void sites(String folder) throws Exception {
        String base = "Sites$Base", own = "Sites$Code";
        w = new ClassWriter(ClassWriter.COMPUTE_FRAMES);
        w.visit(V1_8, ACC_PUBLIC, own, null, base, new String[]{"Sites$Cases"});
        m = w.visitMethod(ACC_PUBLIC, "<init>", "()V", null, null); m.visitCode(); m.visitVarInsn(ALOAD, 0); m.visitMethodInsn(INVOKESPECIAL, base, "<init>", "()V", false); done();
        m = w.visitMethod(ACC_PUBLIC, "who", "()Ljava/lang/String;", null, null); m.visitCode(); text("code"); op(ARETURN); m.visitMaxs(0, 0); m.visitEnd();
        m = w.visitMethod(ACC_PUBLIC, "run", "(I)" + OBJECT, null, new String[]{"java/lang/Throwable"}); m.visitCode();
        Object[] constants = {
            Type.getType("()V"), Type.getType("(IJFDZBCS)[[I"), Type.getType("(LSites$Base;[LSites$Cases;)Ljava/util/List;"), Type.getType("([Ljava/lang/String;J)J"), Type.getType("(LSites$Code;)LSites$Code;"),
            new Handle(H_GETFIELD, base, "number", "I"), new Handle(H_GETSTATIC, base, "text", "Ljava/lang/String;"), new Handle(H_PUTFIELD, base, "number", "I"), new Handle(H_PUTSTATIC, base, "text", "Ljava/lang/String;"),
            new Handle(H_INVOKEVIRTUAL, base, "who", "()Ljava/lang/String;"), new Handle(H_INVOKESTATIC, base, "twice", "(J)J"), new Handle(H_INVOKESPECIAL, base, "who", "()Ljava/lang/String;"),
            new Handle(H_NEWINVOKESPECIAL, base, "<init>", "(I)V"), new Handle(H_INVOKEINTERFACE, "java/util/List", "size", "()I")};
        Label other = new Label();
        Label[] cases = new Label[200];
        java.util.Arrays.fill(cases, other);
        for (int i = 0; i < cases.length; ++i) if (i < constants.length || (i >= 20 && i < 26) || (i >= 30 && i < 37) || i >= 100) cases[i] = new Label();
        m.visitVarInsn(ILOAD, 1); m.visitTableSwitchInsn(0, cases.length - 1, other, cases);
        for (int i = 0; i < cases.length; ++i) {
            if (cases[i] == other) continue;
            at(cases[i]);
            if (i < constants.length) m.visitLdcInsn(constants[i]);
            else if (i >= 100) dynamic("slow", "()" + OBJECT, boot("slow", ""));       // all share one entry of the constant pool
            else switch (i) {
            case 20: number(4); longs(1L << 33); dynamic("two", "(IJ)Ljava/lang/String;", boot("plain", "")); break;
            case 21: case 22: op(ACONST_NULL); dynamic("one", "(" + OBJECT + ")" + OBJECT, boot("one", "Ljava/lang/String;"), "text "); break;
            case 23: longs(5); m.visitLdcInsn(2.5); dynamic("three", "(JD)" + OBJECT, boot("three", "IDLjava/lang/Class;"), -7, 0.5, Type.getType("[LSites;")); break;
            case 24: dynamic("handles", "()" + OBJECT, boot("handles", "Ljava/lang/invoke/MethodHandle;Ljava/lang/invoke/MethodType;JF"), constants[10], constants[1], 1L << 34, 1.5f); break;
            case 25: dynamic("rest", "()" + OBJECT, boot("rest", "[" + OBJECT), 1, "a", 2L, 3.0, 4f, Type.getType("Ljava/lang/String;")); break;
            case 30: dynamic("angry", "()" + OBJECT, boot("angry", "")); break;
            case 31: dynamic("empty", "()" + OBJECT, boot("empty", "")); break;
            case 32: dynamic("wrong", "()" + OBJECT, boot("wrong", "")); break;
            case 33: dynamic("notASite", "()" + OBJECT, new Handle(H_INVOKESTATIC, "Sites", "notASite", LOOKUP + ")" + OBJECT)); break;
            case 34: dynamic("missing", "()" + OBJECT, boot("missing", "")); break;
            case 35: m.visitLdcInsn(Type.getType("(LSites$Missing;)V")); break;
            case 36: m.visitLdcInsn(new Handle(H_INVOKEVIRTUAL, base, "missing", "()V")); break;
            }
            op(ARETURN);
        }
        at(other); text("no such case"); op(ARETURN);
        m.visitMaxs(0, 0); m.visitEnd(); w.visitEnd();
        Files.write(Paths.get(folder, own + ".class"), w.toByteArray());
    }
    public static void main(String[] args) throws Exception { stack(args[0]); wide(args[0]); subroutines(args[0]); big(args[0]); code(args[0]); sites(args[0]); }
}
