import java.util.*;
/** Method.invoke with methods of interfaces. */
public class Invoke {
    public interface Shape { int one(); String two(String s); default int three() { return 3; } }
    static class Square implements Shape { public int zzz() { return 99; } public int one() { return 1; } public String two(String s) { return "two" + s; } }
    static abstract class Part implements Shape { }
    static class Round extends Part { public int one() { return 11; } public String two(String s) { return "round" + s; } public int three() { return 33; } }
    static class Bare extends Part { public int one() { return 21; } public String two(String s) { return s; } }
    public static void main(String[] args) throws Exception {
        for (Shape s : new Shape[]{new Square(), new Round(), new Bare()}) System.out.println(Shape.class.getMethod("one").invoke(s) + " " + Shape.class.getMethod("two", String.class).invoke(s, "x") + " " + Shape.class.getMethod("three").invoke(s));
        System.out.println(Collection.class.getMethod("isEmpty").invoke(new ArrayDeque<String>()) + " " + Runnable.class.getMethod("run").invoke(new Thread()) + " " + List.class.getMethod("size").invoke(new ArrayList<String>(Arrays.asList("a", "b"))));
        System.out.println(Map.class.getMethod("get", Object.class).invoke(new HashMap<String, String>(Collections.singletonMap("k", "v")), "k") + " " + Comparable.class.getMethod("compareTo", Object.class).invoke("a", "b") + " " + List.class.getMethod("hashCode").invoke(new ArrayList<String>()));
        System.out.println(Part.class.getMethod("one").invoke(new Round()) + " " + Object.class.getMethod("toString").invoke("text") + " " + AbstractCollection.class.getMethod("size").invoke(new ArrayList<String>()));
    }
}
