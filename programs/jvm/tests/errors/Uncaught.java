public class Uncaught {
    static class Fault extends Exception { Fault(String m, Throwable c) { super(m, c); } }
    static void inner(int n) { if (n == 0) throw new IllegalStateException("deep"); inner(n - 1); }
    static void outer() throws Fault { try { inner(3); } catch (IllegalStateException e) { throw new Fault("wrapped", e); } finally { System.out.println("finally"); } }
    public static void main(String[] args) throws Exception { if (args.length > 0) System.exit(Integer.parseInt(args[0])); outer(); }
}
