#!/bin/bash
# Performance benchmark of a tDisk with three tiers:
#   - ram:    RAM disk (brd)
#   - normal: loop device on a file on the system disk
#   - slow:   like normal, but delayed with dm-delay
# Phases (all with direct I/O on the tDisk, page cache dropped before each one):
#   seq_write, seq_read, rand_read_4k, rand_write_4k, rand_rw_16k (70% read)
# Then the optimizer is measured. Scenarios:
#   opt_noise: right after the random phases. The access counts of almost
#              all sectors differ only randomly; thanks to the hysteresis
#              the optimizer should not try to sort them.
# For the following scenarios the access counts are cleared first:
#   opt_cache: only the cache reserve has to be refilled on the RAM disk
#              (the phases before filled the whole tDisk)
#   opt_write: WRITE_MB of random 16k writes in the middle of the tDisk
#   opt_hot:   random 4k reads on the last HOT_MB of the tDisk (hotspot)
# After each scenario the tDisk is left idle and the script waits until the
# optimizer is finished. Measured are:
#   _start_s     time until the optimizer started working
#   _done_s      time until it finished
#   _cpu_s       CPU time of the worker thread
#   _wakeups     how often the worker thread ran
#   _moved_mib   data of all logical sectors which got a new physical position
#   _on_ram_percent  percentage of the sectors of the scenario which are on the
#                RAM disk afterwards: the accessed sectors of the region for
#                opt_write/opt_hot, the cache sectors for opt_cache
# The activity of the optimizer is taken from /proc/<pid>/schedstat of the
# worker thread (it runs for every step and sleeps when there is nothing
# to do): it is finished when the thread neither ran nor used CPU time for
# OPT_QUIET seconds.
# The I/O statistics of the internal devices can't be used for that: tDisk
# uses buffered I/O on them, so the I/O happens when the page cache writes
# back. This works without any support of the driver, so old versions are
# measured the same way. hot_after measures the hotspot reads again.
#
# Usage: sudo tests/benchmark.sh [label]
# Environment (defaults in brackets):
#   TD_KO [kernel_module/tdisk.ko]  TDISK_BIN [backend/tdisk]
#   RAM_MB [256] NORMAL_MB [1024] SLOW_MB [768] SLOW_DELAY_MS [2] BS [16384]
#   SKIP_NOISE [0] RUNTIME [30] HOT_MB [16] WRITE_MB [128] OPT_QUIET [5] OPT_TIMEOUT [1800]
#   BENCH_DIR [/var/tmp/tdisk-bench]
#   RESULT_DIR [/var/tmp/tdisk-bench-results]
# The results are printed and stored in $RESULT_DIR/<label>.txt.
# Compare two results with tests/bench_compare.sh <a.txt> <b.txt>.

TD_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TD_KO="${TD_KO:-$TD_ROOT/kernel_module/tdisk.ko}"
TDISK_BIN="${TDISK_BIN:-$TD_ROOT/backend/tdisk}"
RAM_MB="${RAM_MB:-256}"
NORMAL_MB="${NORMAL_MB:-1024}"
SLOW_MB="${SLOW_MB:-768}"
SLOW_DELAY_MS="${SLOW_DELAY_MS:-2}"
BS="${BS:-16384}"
RUNTIME="${RUNTIME:-30}"
HOT_MB="${HOT_MB:-16}"
WRITE_MB="${WRITE_MB:-128}"
OPT_QUIET="${OPT_QUIET:-5}"
OPT_TIMEOUT="${OPT_TIMEOUT:-1800}"
BENCH_DIR="${BENCH_DIR:-/var/tmp/tdisk-bench}"
RESULT_DIR="${RESULT_DIR:-/var/tmp/tdisk-bench-results}"
LABEL="${1:-$(date +%Y%m%d-%H%M%S)}"

[ "$(id -u)" -eq 0 ] || { echo "Must be run as root" >&2; exit 2; }
for c in fio python3 dmsetup losetup; do command -v $c >/dev/null || { echo "$c is missing" >&2; exit 2; }; done
[ -f "$TD_KO" ] || { echo "Missing $TD_KO" >&2; exit 2; }

mkdir -p "$BENCH_DIR" "$RESULT_DIR"
RESULT="$RESULT_DIR/$LABEL.txt"
: > "$RESULT"

td() { "$TDISK_BIN" --temporary=yes "$@" 2>&1 | grep -v " DEBUG: \| INFO: "; }
log() { echo "[benchmark $LABEL] $*"; }
result() { echo "$1=$2" >> "$RESULT"; printf '  %-28s %s\n' "$1" "$2"; }
drop_caches() { sync; echo 3 > /proc/sys/vm/drop_caches; }

DEV=""
LOOP_NORMAL=""
LOOP_SLOW=""
cleanup() {
	set +e
	[ -n "$DEV" ] && [ -b "$DEV" ] && for i in $(seq 1 20); do td remove "$DEV" | grep -q removed && break; sleep 0.5; done
	lsmod | grep -q "^tdisk " && rmmod tdisk
	dmsetup remove --retry td_bench_slow 2>/dev/null
	[ -n "$LOOP_SLOW" ] && losetup -d "$LOOP_SLOW"
	[ -n "$LOOP_NORMAL" ] && losetup -d "$LOOP_NORMAL"
	lsmod | grep -q "^brd " && rmmod brd
	rm -f "$BENCH_DIR/normal" "$BENCH_DIR/slow"
}
trap cleanup EXIT

# ------------------------------------------------------------------ setup
cleanup
lsmod | grep -q "^brd " && { echo "brd is already loaded, can't use it for the benchmark" >&2; exit 2; }
modprobe brd rd_nr=1 rd_size=$((RAM_MB * 1024)) max_part=0 || exit 2
RAM=/dev/ram0

dd if=/dev/zero of="$BENCH_DIR/normal" bs=1M count="$NORMAL_MB" status=none
dd if=/dev/zero of="$BENCH_DIR/slow" bs=1M count="$SLOW_MB" status=none
LOOP_NORMAL="$(losetup --find --show --direct-io=on "$BENCH_DIR/normal")"
LOOP_SLOW="$(losetup --find --show --direct-io=on "$BENCH_DIR/slow")"
modprobe dm-delay || exit 2
dmsetup create td_bench_slow --table "0 $(blockdev --getsz "$LOOP_SLOW") delay $LOOP_SLOW 0 $SLOW_DELAY_MS" || exit 2
SLOW=/dev/mapper/td_bench_slow
drop_caches

log "module: $TD_KO"
insmod "$TD_KO" || exit 2
sleep 0.3

VMALLOC_BEFORE="$(awk '/VmallocUsed/ { print $2 }' /proc/meminfo)"
T0=$(date +%s.%N)
DEV="$(td add "$BS" | grep -o '/dev/td[0-9]*' | head -1)"
[ -b "$DEV" ] || { echo "Can't create tDisk" >&2; exit 1; }
# The slow device is added first: the driver has to find the fastest one itself
for d in "$SLOW" "$LOOP_NORMAL" "$RAM"; do
	td add_disk "$DEV" "$d" | grep -q "Successfully added" || { echo "Can't add $d" >&2; exit 1; }
done
T1=$(date +%s.%N)
VMALLOC_AFTER="$(awk '/VmallocUsed/ { print $2 }' /proc/meminfo)"
SIZE="$(blockdev --getsize64 "$DEV")"
SIZE_MB=$((SIZE / 1048576))
HOT_OFFSET=$(( (SIZE_MB - HOT_MB) * 1048576 ))

{
	echo "# tDisk benchmark $LABEL, $(date)"
	echo "# module=$TD_KO"
	echo "# ram=${RAM_MB}MiB normal=${NORMAL_MB}MiB slow=${SLOW_MB}MiB+${SLOW_DELAY_MS}ms blocksize=$BS runtime=${RUNTIME}s hot=${HOT_MB}MiB write=${WRITE_MB}MiB quiet=${OPT_QUIET}s"
} >> "$RESULT"
log "tDisk $DEV with $SIZE_MB MiB"
result tdisk_size_mib "$SIZE_MB"
result setup_seconds "$(echo "$T1 - $T0" | bc | xargs printf '%.1f')"
result index_ram_kib "$((VMALLOC_AFTER - VMALLOC_BEFORE))"

# ------------------------------------------------------------------ fio phases
# fio_phase <name> <fio args...>: runs fio and stores time, bandwidth, IOPS and latency
fio_phase() {
	local name="$1" json t0 t1
	shift
	drop_caches
	json="$BENCH_DIR/$name.json"
	t0=$(date +%s.%N)
	fio --name="$name" --filename="$DEV" --ioengine=libaio --direct=1 --randrepeat=1 --random_generator=tausworthe64 \
		--output-format=json --output="$json" "$@" || { result "${name}_error" "fio failed"; return; }
	t1=$(date +%s.%N)
	python3 - "$json" "$name" "$(echo "$t1 - $t0" | bc)" >> "$RESULT" <<'EOF'
import json, sys
j = json.load(open(sys.argv[1]))["jobs"][0]
name, wall = sys.argv[2], float(sys.argv[3])
out = {"seconds": "%.1f" % wall}
for d in ("read", "write"):
    if j[d]["io_bytes"] > 0:
        out[d + "_mib_s"] = "%.1f" % (j[d]["bw_bytes"] / 1048576)
        out[d + "_iops"] = "%.0f" % j[d]["iops"]
        out[d + "_lat_us"] = "%.0f" % (j[d]["clat_ns"]["mean"] / 1000)
for k, v in out.items():
    print("%s_%s=%s" % (name, k, v))
EOF
	grep "^${name}_" "$RESULT" | sed 's/=/ /' | while read -r k v; do printf '  %-28s %s\n' "$k" "$v"; done
}

log "sequential write of the whole tDisk"
fio_phase seq_write --rw=write --bs=1M --size="${SIZE_MB}M" --iodepth=4 --end_fsync=1

log "sequential read of the whole tDisk"
fio_phase seq_read --rw=read --bs=1M --size="${SIZE_MB}M" --iodepth=4

log "random reads 4k"
fio_phase rand_read_4k --rw=randread --bs=4k --size="${SIZE_MB}M" --iodepth=16 --runtime="$RUNTIME" --time_based

log "random writes 4k"
fio_phase rand_write_4k --rw=randwrite --bs=4k --size="${SIZE_MB}M" --iodepth=16 --runtime="$RUNTIME" --time_based --end_fsync=1

log "random read/write 16k (70% read)"
fio_phase rand_rw_16k --rw=randrw --rwmixread=70 --bs=16k --size="${SIZE_MB}M" --iodepth=16 --runtime="$RUNTIME" --time_based --end_fsync=1

# ------------------------------------------------------------------ optimizer
RAM_ID="$(for i in 1 2 3; do [ "$(td get_device_info "$DEV" $i | awk '$1 == "path" { print $3 }')" == "$RAM" ] && echo $i; done)"
[ -n "$RAM_ID" ] || { echo "RAM disk not found in the tDisk" >&2; exit 1; }

# on_ram_percent <first logical sector> <count> [accessed]: percentage of the sectors
# of the range which are on the RAM disk. With "accessed" only sectors with an access
# count > 0 are taken into account.
on_ram_percent() {
	td get_all_sector_indices "$DEV" | awk -v first="$1" -v count="$2" -v id="$RAM_ID" -v acc="${3:-}" '
		$1 == "logical_sector" { l = $3; d = 0 }
		$1 == "disk" { d = $3 }
		$1 == "access_count" && d != 0 && l >= first && l < first + count && (acc == "" || $3 > 0) { total++; if(d == id) n++ }
		END { printf "%d\n", total ? n * 100 / total : 0 }'
}

# The worker thread of the tDisk. The newest thread with the name is taken
# (older versions restart it when a device is added).
WORKER_PID="$(pgrep -n -x "$(basename "$DEV")")"
[ -n "$WORKER_PID" ] || { echo "Worker thread not found" >&2; exit 1; }
worker_runtime_ns() { awk '{ print $1 }' "/proc/$WORKER_PID/schedstat"; }
worker_runs() { awk '{ print $3 }' "/proc/$WORKER_PID/schedstat"; }

# placement <file>: stores the physical position of every logical sector
placement() {
	td get_all_sector_indices "$DEV" | awk '
		$1 == "logical_sector" { l = $3 }
		$1 == "disk" { d = $3 }
		$1 == "sector" { print l, d, $3 }' | sort -k1,1 > "$1"
}

# wait_optimizer <name> <first logical sector> <count> [accessed]: waits until the optimizer
# is idle and stores the results (see on_ram_percent for the arguments)
wait_optimizer() {
	local name="$1" t0 now runs runs0 last_runs ns ns0 last_ns started="" last_change done_s timeout=0 moved
	placement "$BENCH_DIR/placement-before"

	# Opening the tDisk for the ioctl above causes a flush request. The
	# optimizer starts 1s after the last request, so the time starts now.
	t0=$(date +%s.%N)
	runs0="$(worker_runs)"; ns0="$(worker_runtime_ns)"
	last_runs=$runs0; last_ns=$ns0; last_change=$t0
	while true; do
		sleep 0.1
		now=$(date +%s.%N)
		runs="$(worker_runs)"
		ns="$(worker_runtime_ns)"
		# Active if the thread was scheduled again or used CPU time (a long
		# computation without sleeping only shows up in the CPU time)
		if [ "$runs" != "$last_runs" ] || [ $((ns - last_ns)) -gt 1000000 ]; then
			[ -z "$started" ] && started="$(echo "$now - $t0" | bc)"
			last_change=$now
			last_runs=$runs
			last_ns=$ns
		fi
		[ "$(echo "$now - $last_change >= $OPT_QUIET" | bc)" == "1" ] && break
		if [ "$(echo "$now - $t0 >= $OPT_TIMEOUT" | bc)" == "1" ]; then timeout=1; break; fi
	done
	done_s="$(echo "$last_change - $t0" | bc)"
	[ -z "$started" ] && started="$done_s"

	result "${name}_start_s" "$(printf '%.1f' "$started")"
	result "${name}_done_s" "$(printf '%.1f' "$done_s")"
	result "${name}_timeout" "$timeout"
	result "${name}_cpu_s" "$(echo "scale=2; ($(worker_runtime_ns) - $ns0) / 1000000000" | bc)"
	result "${name}_wakeups" "$((last_runs - runs0))"

	placement "$BENCH_DIR/placement-after"
	moved="$(join "$BENCH_DIR/placement-before" "$BENCH_DIR/placement-after" | awk '$2 != $4 || $3 != $5 { n++ } END { print n + 0 }')"
	result "${name}_moved_mib" "$((moved * BS / 1048576))"
	result "${name}_on_ram_percent" "$(on_ram_percent "$2" "$3" "${4:-}")"
}

MAX_SECTORS="$(td get_max_sectors "$DEV" | tail -1)"
if [ "${SKIP_NOISE:-0}" != "1" ]; then
	log "optimizer after the random phases (noise)"
	wait_optimizer opt_noise $((SIZE / BS)) $((MAX_SECTORS - SIZE / BS))
fi

log "optimizer: clearing access counts, the cache reserve is refilled"
td clear_access_count "$DEV" > /dev/null
wait_optimizer opt_cache $((SIZE / BS)) $((MAX_SECTORS - SIZE / BS))

WRITE_OFFSET=$(( SIZE_MB / 2 * 1048576 ))
log "optimizer after writes: clearing access counts, writing $WRITE_MB MiB at offset $((WRITE_OFFSET / 1048576)) MiB"
td clear_access_count "$DEV" > /dev/null
result opt_write_on_ram_percent_before "$(on_ram_percent $((WRITE_OFFSET / BS)) $((WRITE_MB * 1048576 / BS)))"
fio_phase opt_write_io --rw=randwrite --bs=16k --offset="$WRITE_OFFSET" --size="${WRITE_MB}M" --iodepth=16 --end_fsync=1
log "waiting for the optimizer"
wait_optimizer opt_write $((WRITE_OFFSET / BS)) $((WRITE_MB * 1048576 / BS)) accessed

log "optimizer with a hotspot: clearing access counts, random reads on the last $HOT_MB MiB"
td clear_access_count "$DEV" > /dev/null
result opt_hot_on_ram_percent_before "$(on_ram_percent $((HOT_OFFSET / BS)) $((HOT_MB * 1048576 / BS)))"
fio_phase hot_before --rw=randread --bs=4k --offset="$HOT_OFFSET" --size="${HOT_MB}M" --iodepth=16 --runtime=20 --time_based
log "waiting for the optimizer"
wait_optimizer opt_hot $((HOT_OFFSET / BS)) $((HOT_MB * 1048576 / BS)) accessed
fio_phase hot_after --rw=randread --bs=4k --offset="$HOT_OFFSET" --size="${HOT_MB}M" --iodepth=16 --runtime=20 --time_based

log "done, results in $RESULT"
