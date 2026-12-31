package small;

public class Main {
    public static int count;
    public static void main(String[] args) throws Exception {
        System.out.println("small.Main " + java.util.Arrays.asList(args) + " " + new other.Helper().name() + " " + Class.forName("extra.Extra").getSimpleName());
        System.out.println(new java.io.File(other.Helper.class.getProtectionDomain().getCodeSource().getLocation().toURI()).getName() + " " + System.getProperty("java.class.path").replaceAll(".*[/\\\\]", ""));
        System.out.println(Main.class.getPackage().getImplementationTitle() + " " + Main.class.getResource("/both.txt").getProtocol());
        try { Class.forName("no.Such"); } catch (ClassNotFoundException e) { System.out.println(e.getMessage()); }
        if (args.length > 1) missing();
    }
    private static void missing() { new other.Gone(); }
}
