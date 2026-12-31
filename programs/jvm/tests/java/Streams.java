import java.io.*;
import java.time.*;
import java.time.format.DateTimeFormatter;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.*;
import java.util.stream.*;

/** The parts of the library that are built on lambdas. */
public class Streams {
    static class Person implements Serializable {
        final String name; final int age; final String town;
        Person(String name, int age, String town) { this.name = name; this.age = age; this.town = town; }
        String getName() { return name; }
        int getAge() { return age; }
        String getTown() { return town; }
        @Override public String toString() { return name + age; }
    }
    static final List<Person> PEOPLE = Arrays.asList(new Person("Ann", 40, "Oslo"), new Person("Bob", 25, "Rome"), new Person("Cid", 25, "Oslo"), new Person("Dee", 31, "Rome"), new Person("Eve", 60, "Bern"));

    static void streams() {
        System.out.println(PEOPLE.stream().filter(p -> p.age < 50).map(Person::getName).collect(Collectors.toList()));
        System.out.println(PEOPLE.stream().sorted(Comparator.comparing(Person::getAge).thenComparing(Person::getName, Comparator.reverseOrder())).map(Object::toString).collect(Collectors.joining(", ", "[", "]")));
        Map<String, Double> towns = PEOPLE.stream().collect(Collectors.groupingBy(Person::getTown, TreeMap::new, Collectors.averagingInt(Person::getAge)));
        System.out.println(towns);
        System.out.println(PEOPLE.stream().collect(Collectors.partitioningBy(p -> p.name.compareTo("C") < 0, Collectors.counting())));
        System.out.println(IntStream.rangeClosed(1, 10).filter(i -> i % 2 == 1).mapToObj(Integer::toString).collect(Collectors.joining("+")) + " " + IntStream.range(0, 100).sum() + " " + IntStream.of(3, 1, 2).summaryStatistics());
        System.out.println(Stream.of("a b", "c", "").flatMap(s -> Arrays.stream(s.split(" "))).filter(s -> !s.isEmpty()).reduce("", String::concat) + " " + Stream.iterate(1, x -> x * 3).limit(8).reduce(0, Integer::sum));
        System.out.println(PEOPLE.stream().map(Person::getAge).max(Comparator.naturalOrder()).get() + " " + PEOPLE.stream().anyMatch(p -> p.age == 31) + " " + PEOPLE.stream().mapToDouble(Person::getAge).average().getAsDouble() + " " + PEOPLE.stream().map(Person::getTown).distinct().count());
        System.out.println(Optional.of("x").map(s -> s + "y").filter(s -> s.length() == 2).orElseGet(() -> "none") + " " + Optional.empty().isPresent() + " " + Optional.ofNullable((String) null).map(String::length).orElse(-1));
        System.out.println("hello".chars().mapToObj(c -> (char) c).sorted(Collections.reverseOrder()).map(String::valueOf).collect(Collectors.joining()) + " " + LongStream.rangeClosed(1, 15).reduce(1, (a, b) -> a * b) + " " + DoubleStream.of(1.5, 2.5).map(Math::sqrt).boxed().collect(Collectors.toList()));
        System.out.println(Arrays.toString(IntStream.range(0, 200).parallel().map(i -> i * i).filter(i -> i % 7 == 1).limit(5).toArray()) + " " + Stream.of(5, 3, 9).sorted().skip(1).peek(x -> { }).collect(Collectors.toMap(x -> x, x -> -x)));
        Map<String, Integer> m = new TreeMap<>();
        for (String s : "to be or not to be".split(" ")) m.merge(s, 1, Integer::sum);
        m.computeIfAbsent("new", String::length); m.computeIfPresent("or", (k, v) -> null); m.replaceAll((k, v) -> v * 10);
        m.forEach((k, v) -> System.out.print(k + "=" + v + " "));
        List<Integer> l = new ArrayList<>(Arrays.asList(5, 2, 8, 1)); l.removeIf(x -> x > 7); l.sort(null); l.replaceAll(x -> x + 1); System.out.println(l);
    }
    static void futures() throws Exception {
        ExecutorService pool = Executors.newFixedThreadPool(2);
        CompletableFuture<Integer> a = CompletableFuture.supplyAsync(() -> 20, pool), b = CompletableFuture.supplyAsync(() -> 22, pool);
        System.out.println(a.thenCombine(b, Integer::sum).thenApply(x -> "sum " + x).get(20, TimeUnit.SECONDS));
        System.out.println(CompletableFuture.supplyAsync(() -> { if (true) throw new IllegalStateException("no"); return 1; }, pool).handle((v, e) -> v + " " + e.getCause().getMessage()).join());
        List<Future<Integer>> all = new ArrayList<>();
        for (int i = 0; i < 5; ++i) { int k = i; all.add(pool.submit(() -> k * k)); }
        int sum = 0;
        for (Future<Integer> f : all) sum += f.get();
        pool.shutdown();
        System.out.println(sum + " " + pool.awaitTermination(20, TimeUnit.SECONDS));
        ThreadLocal<Integer> local = ThreadLocal.withInitial(() -> 3);
        System.out.println(local.get());
    }
    static void times() {
        LocalDate d = LocalDate.of(2024, 2, 28);
        System.out.println(d.plusDays(2) + " " + d.getDayOfWeek() + " " + d.isLeapYear() + " " + Period.between(d, LocalDate.of(2025, 4, 1)) + " " + d.with(java.time.temporal.TemporalAdjusters.lastDayOfMonth()));
        LocalDateTime t = LocalDateTime.of(d, LocalTime.of(23, 59, 58)).plusSeconds(5);
        System.out.println(t + " " + t.format(DateTimeFormatter.ofPattern("yyyy/MM/dd HH:mm:ss EEE")) + " " + Duration.ofSeconds(3725) + " " + LocalDate.parse("2020-12-31").getDayOfYear());
        System.out.println(ZonedDateTime.of(t, ZoneId.of("Europe/Berlin")).toInstant() + " " + Instant.ofEpochSecond(1_000_000_000) + " " + ZonedDateTime.of(2024, 7, 1, 12, 0, 0, 0, ZoneId.of("America/Sao_Paulo")).getOffset());
    }
    static void serial() throws Exception {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (ObjectOutputStream s = new ObjectOutputStream(o)) { s.writeObject(new ArrayList<>(PEOPLE)); s.writeObject(new HashMap<>(Collections.singletonMap("k", new int[] {1, 2}))); s.writeObject(DayOfWeek.MONDAY); s.writeObject(LocalDate.of(2000, 1, 2)); }
        try (ObjectInputStream s = new ObjectInputStream(new ByteArrayInputStream(o.toByteArray()))) { System.out.println(s.readObject() + " " + ((int[]) ((Map<?, ?>) s.readObject()).get("k")).length + " " + (s.readObject() == DayOfWeek.MONDAY) + " " + s.readObject() + " " + o.size()); }
        class Unfit { }
        try { new ObjectOutputStream(o).writeObject(new Unfit()); } catch (NotSerializableException e) { System.out.println(e.getMessage()); }
    }
    public static void main(String[] args) throws Exception { streams(); futures(); times(); serial(); }
}
