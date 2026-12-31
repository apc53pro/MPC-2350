interface P { default String m() { return "P"; } }
interface Q { String n(); }
interface R extends P, Q { }
interface S { }
class Both implements R, S { public String n() { return "n"; } }
class Lost { }
class Child extends Lost { }
/** Q and S get a method m later, and Lost is deleted (see tests/errors/later). */
public class Changed {
    static void name(String n) { try { System.out.println(Class.forName(n)); } catch (Throwable e) { System.out.println(e); } }
    public static void main(String[] a) {
        Both b = new Both(); System.out.println(b.n());
        try { System.out.println(((P) b).m()); } catch (Throwable e) { System.out.println(e.getClass()); }
        try { System.out.println(b.m()); } catch (Throwable e) { System.out.println(e.getClass()); }
        name("Child"); name("changed"); try { new Child(); } catch (Throwable e) { System.out.println(e); }
    }
}
