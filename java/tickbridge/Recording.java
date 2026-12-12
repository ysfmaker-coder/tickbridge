package tickbridge;

import java.io.IOException;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.zip.CRC32;

/**
 * Single-writer protocol encoder. Caller owns the stream, calls finish() exactly
 * once and discards the entire stream after any I/O failure.
 */
public final class Recording {
    public static final int MAX_TICKS = 1_000_000;

    public enum Phase {
        NORMAL(0), SAVE(1), EXPLORE(2), RAID(3);
        private final int code;
        Phase(int value) { code = value; }
    }

    /** Values are aggregates only. Negative values and missing samples have no sentinel. */
    public record Tick(int workUs, int players, int chunks, int heapMiB, Phase phase) {
        public Tick {
            bounded("work_us", workUs, 1, 60_000_000);
            bounded("players", players, 0, 5_000);
            bounded("chunks", chunks, 0, 65_535);
            bounded("heap_mib", heapMiB, 1, 16_777_216);
            if (phase == null) throw new IllegalArgumentException("missing phase");
        }
    }

    private final OutputStream out;
    private final ByteBuffer buf = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN);
    private final CRC32 frameCrc = new CRC32();
    private final CRC32 sessionCrc = new CRC32();
    private Phase phase = Phase.NORMAL;
    private int seq;
    private int ticks;
    private boolean finished;

    public Recording(OutputStream output, int budgetUs) throws IOException {
        bounded("budget_us", budgetUs, 1_000, 1_000_000);
        out = output;
        buf.putInt(0x47524254).put((byte) 1).put((byte) 0).putShort((short) 0).putInt(budgetUs);
        flushBlock(true);
    }

    public void append(Tick tick) throws IOException {
        checkOpen();
        if (ticks == MAX_TICKS) throw new IllegalArgumentException("too many ticks");
        if (tick.phase() != phase) {
            phase = tick.phase();
            begin(2, 1).put((byte) phase.code);
            flushBlock(true);
        }
        begin(1, 12).putInt(tick.workUs()).putShort((short) tick.players())
                    .putShort((short) tick.chunks()).putInt(tick.heapMiB());
        flushBlock(true);
        ticks++;
    }

    public void finish() throws IOException {
        checkOpen();
        if (ticks == 0) throw new IllegalArgumentException("empty recording");
        finished = true;
        begin(255, 8).putInt(ticks).putInt((int) sessionCrc.getValue());
        flushBlock(false);
        out.flush();
    }

    private void checkOpen() {
        if (finished) throw new IllegalStateException("recording is closed");
    }

    private ByteBuffer begin(int kind, int length) {
        return buf.clear().put((byte) kind).put((byte) 1).putShort((short) length).putInt(seq++);
    }

    private void flushBlock(boolean include) throws IOException {
        frameCrc.reset();
        frameCrc.update(buf.array(), 0, buf.position());
        buf.putInt((int) frameCrc.getValue());
        if (include) sessionCrc.update(buf.array(), 0, buf.position());
        out.write(buf.array(), 0, buf.position());
    }

    static int bounded(String field, int value, int low, int high) {
        if (value < low || value > high)
            throw new IllegalArgumentException(field + " must be in [" + low + ", " + high + "]");
        return value;
    }
}
