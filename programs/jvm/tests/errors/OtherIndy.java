/** error_tests.py renames the bootstrap class in it: a use of invokedynamic that the VM does not know. */
public class OtherIndy {
    public static void main(String[] args) { Runnable r = () -> { }; r.run(); }
}
