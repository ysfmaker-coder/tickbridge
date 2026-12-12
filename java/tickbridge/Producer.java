package tickbridge;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.Random;
import tickbridge.Recording.Phase;
import tickbridge.Recording.Tick;

public final class Producer {
    private static final String HEADER = "work_us,players,chunks,heap_mib,phase";
    private static final String USAGE = """
        usage: java -jar producer.jar simulate FILE.tkb COUNT [SEED]
               java -jar producer.jar import INPUT.csv FILE.tkb [BUDGET_US]""";

    private Producer() {}

    public static void main(String[] args) {
        try {
            produce(args);
        } catch (IllegalArgumentException ex) {
            System.err.println("input: " + ex.getMessage());
            System.exit(2);
        } catch (IOException ex) {
            System.err.println("I/O: " + ex.getMessage());
            System.exit(3);
        }
    }

    private static void produce(String[] args) throws IOException {
        if (args.length < 3 || args.length > 4) throw new IllegalArgumentException(USAGE);
        boolean simulate = switch (args[0]) {
            case "simulate" -> true;
            case "import" -> false;
            default -> throw new IllegalArgumentException(USAGE);
        };
        int count = simulate
            ? Recording.bounded("COUNT", decimal(args[2]), 1, Recording.MAX_TICKS) : 0;
        int budget = !simulate && args.length == 4 ? decimal(args[3]) : 50_000;
        long seed = simulate && args.length == 4 ? Long.parseLong(args[3]) : 42L;
        Path target = Path.of(simulate ? args[1] : args[2]).toAbsolutePath();
        if (Files.exists(target, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("destination already exists: " + target);
        Path scratch = Files.createTempFile(target.getParent(), ".tickbridge-", ".part");
        try {
            try (var stream = new BufferedOutputStream(Files.newOutputStream(scratch))) {
                Recording recording = new Recording(stream, budget);
                if (simulate) generate(recording, count, seed);
                else load(recording, Path.of(args[1]));
                recording.finish();
            }
            Files.move(scratch, target);
        } finally {
            Files.deleteIfExists(scratch);
        }
    }

    // A repeatable synthetic workload; use the CSV adapter to analyse actual measurements.
    private static void generate(Recording recording, int count, long seed) throws IOException {
        Random random = new Random(seed);
        for (int i = 0; i < count; i++) {
            int pos = i % 600;
            Phase phase = pos >= 540 ? Phase.RAID : pos >= 420 ? Phase.EXPLORE
                        : pos >= 404 ? Phase.SAVE : Phase.NORMAL;
            int work = 18_000 + random.nextInt(15_001) + switch (phase) {
                case SAVE -> 65_000 + random.nextInt(40_001);
                case EXPLORE -> random.nextInt(29_001);
                case RAID -> 11_000 + random.nextInt(18_001);
                case NORMAL -> 0;
            };
            if (i % 997 == 71) work += 180_000;
            int players = 28 + pos / 20 + random.nextInt(5);
            int chunks = 780 + 16 * players + (phase == Phase.EXPLORE ? 500 : 0);
            recording.append(new Tick(work, players, chunks, 1100 + 3 * (i % 310), phase));
        }
    }

    private static int decimal(String token) {
        if (token.isEmpty() || token.length() > 9 ||
                !token.chars().allMatch(ch -> ch >= '0' && ch <= '9'))
            throw new IllegalArgumentException("expected unsigned decimal integer");
        return Integer.parseInt(token);
    }

    private static void load(Recording recording, Path input) throws IOException {
        try (var stream = new BufferedInputStream(Files.newInputStream(input))) {
            if (!HEADER.equals(readLine(stream))) throw new IllegalArgumentException("header: " + HEADER);
            for (int row = 2; ; row++) {
                try {
                    String line = readLine(stream);
                    if (line == null) return;
                    String[] s = line.split(",", -1);
                    if (s.length != 5) throw new IllegalArgumentException("expected five fields");
                    recording.append(new Tick(decimal(s[0]), decimal(s[1]), decimal(s[2]),
                                          decimal(s[3]), Phase.valueOf(s[4])));
                } catch (IllegalArgumentException ex) {
                    throw new IllegalArgumentException("row " + row + ": " + ex.getMessage(), ex);
                }
            }
        }
    }

    // Byte-by-byte over a buffered stream avoids allocating unbounded lines.
    private static String readLine(InputStream in) throws IOException {
        StringBuilder result = new StringBuilder();
        for (;;) {
            int b = in.read();
            if (b < 0) return result.isEmpty() ? null : result.toString();
            if (b == '\n') return result.toString();
            if (b == '\r' && in.read() == '\n') return result.toString();
            if (b < 32 || b > 126 || result.length() >= 120)
                throw new IllegalArgumentException("expected <=120 printable ASCII bytes, LF or CRLF");
            result.append((char) b);
        }
    }
}
