import java.lang.reflect.Constructor;

/** Starts the game's own run() without a window: the title screen. ahy: its Minecraft for a window; dr: the player's name; k: the player, l: a server's name. */
public class Title {
    public static void main(String[] args) throws Exception {
        Constructor<?> c = Class.forName("ahy").getDeclaredConstructors()[0];
        c.setAccessible(true);
        Object game = c.newInstance(null, null, null, 640, 480, false, null);
        Class<?> minecraft = Class.forName("net.minecraft.client.Minecraft");
        minecraft.getField("k").set(game, Class.forName("dr").getConstructor(String.class, String.class).newInstance("Player", ""));
        minecraft.getField("l").set(game, "localhost");
        ((Runnable) game).run();
    }
}
