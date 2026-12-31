// args: one two three
public class Hello {
    public static void main(String[] args) {
        System.out.println("hello");
        for (String a : args) System.out.println(a);
        System.err.println("to errors");
    }
}
