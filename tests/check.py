"""Black-box tests; deliberately no implementation code shared with either side."""
import csv
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import zlib

if not __debug__:
    raise RuntimeError("Run Python without -O: assertions are part of the test suite")

JAVA, JAR, CLI = sys.argv[1:]
EXAMPLES = Path(__file__).resolve().parents[1] / "examples"
PHASES = ["NORMAL", "SAVE", "EXPLORE", "RAID"]
calls = 0


def run(*args, code=0):
    global calls
    calls += 1
    p = subprocess.run([str(x) for x in args], capture_output=True, timeout=30, check=False)
    assert p.returncode == code, (args, p.returncode, p.stderr[:600])
    if code in (1, 2, 3):
        assert not p.stdout and p.stderr, args
    if code == 1:
        assert p.stderr.startswith(b'invalid recording: offset '), p.stderr[:300]
    return p.stdout


def java(*args, code=0):
    return run(JAVA, "-jar", JAR, *args, code=code)


def pack(fmt, *args):
    return struct.pack("<" + fmt, *args)


def crc(data):
    return pack("I", zlib.crc32(data))


def block(data):
    return data + crc(data)


def header(budget=50000, major=1, minor=0, flags=0, magic=b"TBRG"):
    return block(pack("4sBBHI", magic, major, minor, flags, budget))


def frame(index, kind, payload, flags=1):
    return block(pack("BBHI", kind, flags, len(payload), index) + payload)


def encode(events, prefix=None, count=None, wrong_crc=False):
    data = bytearray(header() if prefix is None else prefix)
    for idx, event in enumerate(events):
        data += frame(idx, *event)
    if count is None:
        count = sum(1 for e in events if e[0] == 1)
    data += frame(len(events), 255, pack("II", count, zlib.crc32(data) ^ int(wrong_crc)))
    return bytes(data)


def tick(work=50000, players=4, chunks=80, heap=234):
    return 1, pack("IHHI", work, players, chunks, heap)


def from_rows(rows):
    mode = 0
    for _, work, players, chunks, heap, phase in rows:
        if phase != mode:
            yield 2, bytes([phase])
            mode = phase
        yield tick(work, players, chunks, heap)


def stats(rows, budget):
    work = sorted(r[1] for r in rows)
    peak = max(rows, key=lambda r: r[1])
    series = []
    for number, duration, *_ in rows:
        if duration > budget:
            if not series or series[-1][-1] != number - 1:
                series.append([])
            series[-1].append(number)
    longest = max(series, key=len, default=[])
    return dict(count=len(rows), missed=sum(map(len, series)), sum_us=sum(work),
                overrun_us=sum(max(0, x - budget) for x in work),
                p50_us=work[-(len(work) * 50 // 100) - 1],
                p95_us=work[-(len(work) * 5 // 100) - 1],
                p99_us=work[-(len(work) // 100) - 1],
                peak_us=peak[1], peak_tick=peak[0], peak_players=max(r[2] for r in rows),
                peak_chunks=max(r[3] for r in rows), peak_heap_mib=max(r[4] for r in rows),
                longest=len(longest), longest_start=longest[0] if longest else 0)


def expect(rows, width, budget=50000):
    windows = [dict(first=i + 1, **stats(rows[i:i + width], budget))
               for i in range(0, len(rows), width)]
    phases = {}
    for phase, name in enumerate(PHASES):
        group = [r for r in rows if r[5] == phase]
        if group:
            phases[name] = stats(group, budget)
    return dict(schema=1, budget_us=budget, skipped_frames=0, window_ticks=width,
                worst_window_first=max(windows, key=lambda x: x["overrun_us"])["first"],
                all=stats(rows, budget), phases=phases, windows=windows)


def golden(root):
    sample = root / "edge data.tkb"
    csv_file = EXAMPLES / "edge.csv"
    rows = []
    with csv_file.open(encoding="ascii", newline="") as f:
        for i, row in enumerate(csv.DictReader(f), 1):
            rows.append((i, int(row["work_us"]), int(row["players"]), int(row["chunks"]),
                         int(row["heap_mib"]), PHASES.index(row["phase"])))
    java("import", csv_file, sample)
    encoded = encode(list(from_rows(rows)))
    assert encoded == sample.read_bytes() == (EXAMPLES / "edge.tkb").read_bytes()
    assert hashlib.sha256(encoded).hexdigest() == "b3a28ce30ede47216ad767b757a609b30d23919f3088339fd54b922ec9c75577"
    check = expect(rows, 100)
    assert json.loads(run(CLI, sample, "--format", "json")) == check
    assert json.loads((EXAMPLES / "edge.json").read_bytes()) == check
    assert b"p95 95.000" in run(CLI, sample, "--max-p95-us", 95000)
    assert json.loads(run(CLI, sample, "--format", "json", "--max-p95-us", 94999, code=4)) == check
    java("simulate", sample, 3, code=3)
    assert sample.read_bytes() == encoded
    demo = root / "demo.tkb"
    java("simulate", demo, 2400, 42)
    assert demo.read_bytes() == (EXAMPLES / "demo.tkb").read_bytes()
    output = run(CLI, demo, "--window", 60, "--format", "html").decode("utf8").replace("\r\n", "\n")
    assert "<script" not in output and "https:" not in output and output.count("<rect ") == 40
    assert "212 из 2400" in output and "361–420" in output
    assert output == (EXAMPLES / "demo.html").read_text(encoding="utf8")
    assert run(CLI, demo, "--window", 20, "--format", "html").count(b"<rect ") == 96
    print("Java -> golden bytes -> C++ -> independent JSON, HTML and CI gates: OK")
    return encoded


def broken(root, golden_file):
    file = root / "bad.tkb"

    def reject(data):
        file.write_bytes(data)
        run(CLI, file, "--format", "json", code=1)

    for cut in range(len(golden_file)):
        reject(golden_file[:cut])
    for index in range(0, len(golden_file), 7):
        damaged = bytearray(golden_file)
        damaged[index] ^= 1
        reject(damaged)
    for opts in [dict(major=2), dict(minor=1), dict(flags=1), dict(magic=b"NOPE"),
                 dict(budget=999), dict(budget=1000001)]:
        reject(encode([tick()], header(**opts)))
    for events in [[], [tick(0)], [tick(60000001)], [tick(heap=0)], [tick(heap=16777217)],
                   [tick(players=5001)], [(3, b"")], [(1, b"")], [(1, tick()[1], 0)],
                   [(1, tick()[1], 2)], [(2, b"\x00"), tick()], [tick(), (2, b"\x02")],
                   [(2, b"\x04"), tick()], [(2, b"\x02"), (2, b"\x03"), tick()],
                   [(2, b""), tick()], [(7, b"x" * 4097, 0), tick()],
                   [(255, b"")], [(23, b"x" * 5, 1), tick()]]:
        reject(encode(events))
    reject(header() + frame(1, *tick()))
    reject(header() + pack("BBHI", 33, 0, 65535, 0))
    reject(encode([tick()], count=8))
    reject(encode([tick()], wrong_crc=True))
    reject(golden_file + b"\x00")
    optional = encode([(42, b"x" * 4096, 0), tick(), (70, b"", 0)])
    file.write_bytes(optional)
    result = json.loads(run(CLI, file, "--format", "json"))
    assert result["skipped_frames"] == 2 and result["all"]["missed"] == 0
    assert b"<aside>" not in run(CLI, file, "--format", "html")
    reject(optional[:42] + b"!" + optional[43:])
    for args in [("--format", "pdf"), ("--window", 19), ("--window", 100001),
                 ("--window", "20x"), ("--max-p95-us", 0), ("--window", 25, "--window", 20)]:
        run(CLI, file, *args, code=2)
    run(CLI, root / "missing", code=3)
    print(f"{len(golden_file)} truncated prefixes, mutations, malformed fields and extensions: OK")


def randomized(root):
    rng = random.Random(25382)
    file = root / "random.tkb"
    for n in [1, 19, 20, 21, 39, 40, 41, 99, 100, 101, 611, 1505, 4099]:
        budget = rng.choice([1000, 50000, 1000000])
        rows = [(i, rng.choice([1, budget, budget + 1, 60000000, rng.randint(1, 60000)]),
                 rng.randint(0, 5000), rng.randint(0, 65535), rng.randint(1, 16777216),
                 rng.randrange(4)) for i in range(1, n + 1)]
        file.write_bytes(encode(list(from_rows(rows)), header(budget)))
        for width in (20, 37, 100000):
            actual = json.loads(run(CLI, file, "--window", width, "--format", "json"))
            assert actual == expect(rows, width, budget), (n, width)
    print("39 independent session/window comparisons including 64-bit sums: OK")


def inputs(root):
    dest = root / "new.tkb"
    source = root / "input.csv"
    head = b"work_us,players,chunks,heap_mib,phase\r\n"
    for row in [b"", b"0,1,2,3,RAID", b"5,1,2,3,unknown", b"1,2,3,4", b"\n",
                b"x" * 121, b"\0", b"-5,1,2,3,SAVE", b"5,1,65536,2,RAID", b"5,1,2,,RAID"]:
        source.write_bytes(head + row)
        java("import", source, dest, code=2)
        assert not dest.exists() and not list(root.glob("*.part"))
    java("simulate", dest, 1000001, code=2)
    source.write_bytes(head + b"60000000,5000,65535,16777216,RAID\r\n1,0,0,1,NORMAL")
    java("import", source, dest, 1000)
    assert dest.read_bytes() == encode([(2, b"\x03"), tick(60000000, 5000, 65535, 16777216),
                                        (2, b"\x00"), tick(1, 0, 0, 1)], header(1000))
    assert json.loads(run(CLI, dest, "--format", "json"))["all"]["missed"] == 1
    print("CSV bounds, CRLF, cleanup and no-overwrite behavior: OK")


with tempfile.TemporaryDirectory(prefix="tickbridge-") as tmp:
    folder = Path(tmp)
    baseline = golden(folder)
    broken(folder, baseline)
    randomized(folder)
    inputs(folder)
print(f"PASS: {calls} process invocations")
