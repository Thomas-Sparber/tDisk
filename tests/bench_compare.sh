#!/bin/bash
# Compares benchmark results (see benchmark.sh).
# Usage: tests/bench_compare.sh <base result...> -- <new result...>
#    or: tests/bench_compare.sh <base result> <new result>
# With several results per side, the mean of each value is used.
python3 - "$@" <<'EOF'
import sys

args = sys.argv[1:]
if "--" in args:
    i = args.index("--")
    base, new = args[:i], args[i+1:]
else:
    base, new = args[:1], args[1:2]
if not base or not new:
    sys.exit("usage: bench_compare.sh <base...> -- <new...>")

def load(files):
    vals = {}
    order = []
    for f in files:
        for line in open(f):
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            try:
                v = float(v)
            except ValueError:
                continue
            if k not in vals:
                vals[k] = []
                order.append(k)
            vals[k].append(v)
    return {k: sum(v) / len(v) for k, v in vals.items()}, order

b, order = load(base)
n, _ = load(new)

# for these values lower is better
lower_better = ("seconds", "lat_us", "ram_kib", "_start_s", "_done_s", "_cpu_s", "_wakeups", "_moved_mib", "_timeout")

print("%-30s %12s %12s %9s" % ("value", "base", "new", "change"))
for k in order:
    if k not in n:
        continue
    bv, nv = b[k], n[k]
    if bv == 0:
        change = ""
    else:
        pct = (nv - bv) / bv * 100
        better = (pct < 0) if k.endswith(lower_better) else (pct > 0)
        change = "%+7.1f%% %s" % (pct, "+" if better and abs(pct) >= 5 else ("-" if abs(pct) >= 5 else " "))
    print("%-30s %12.1f %12.1f %s" % (k, bv, nv, change))
print("\n+ = at least 5% better, - = at least 5% worse")
EOF
