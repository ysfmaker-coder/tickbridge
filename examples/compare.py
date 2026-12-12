"""Same latency distribution; radically different temporal pattern."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

if len(sys.argv) != 3:
    raise SystemExit("usage: python examples/compare.py PATH/producer.jar PATH/tickbridge")

jar, cli = sys.argv[1:]


def measure(folder, label, slow_ticks):
    csv_path = folder / (label + ".csv")
    tkb = folder / (label + ".tkb")
    rows = ["work_us,players,chunks,heap_mib,phase"]
    for n in range(1, 201):
        work = 90000 if n in slow_ticks else 30000
        rows.append(f"{work},24,800,1200,NORMAL")
    csv_path.write_text("\n".join(rows) + "\n", encoding="ascii")
    subprocess.run(["java", "-jar", jar, "import", csv_path, tkb], check=True)
    report = json.loads(subprocess.check_output([cli, tkb, "--format", "json", "--window", "20"]))
    s = report["all"]
    worst = max(w["overrun_us"] for w in report["windows"])
    print(f"{label:10} {s['sum_us'] // s['count']:7} {s['p95_us']:7} {s['missed']:7} "
          f"{s['overrun_us']:10} {s['longest']:8} {worst:14}")
    return s["sum_us"], s["p95_us"], s["missed"], s["overrun_us"], s["longest"], worst


with TemporaryDirectory(prefix="tickbridge-compare-") as tmp:
    root = Path(tmp)
    print("pattern    mean_us  p95_us  missed  excess_us  longest worst_20t_us")
    regular = measure(root, "periodic", set(range(10, 201, 10)))
    burst = measure(root, "clustered", set(range(91, 111)))
    if regular != (7200000, 90000, 20, 800000, 1, 80000):
        raise SystemExit("periodic benchmark mismatch")
    if burst != (7200000, 90000, 20, 800000, 20, 400000):
        raise SystemExit("clustered benchmark mismatch")
