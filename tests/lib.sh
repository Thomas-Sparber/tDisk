#!/bin/bash
#
# Common helpers for the tDisk integration tests.
#
# The tests need root (loading modules, loop devices, device mapper) and
# a built kernel module and backend. They only use temporary files in
# $TD_TEST_DIR (default: /tmp/tdisk-tests) and never touch real disks.
#

TD_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TD_KO="$TD_ROOT/kernel_module/tdisk.ko"
TDISK_BIN="$TD_ROOT/backend/tdisk"
TD_TEST_DIR="${TD_TEST_DIR:-/tmp/tdisk-tests}"

TD_FAILED=0
TD_PASSED=0
TD_CLEANUP_CMDS=()

if [ "$(id -u)" -ne 0 ]; then
	echo "The tests must be run as root (e.g. sudo $0)" >&2
	exit 2
fi

# ---------------------------------------------------------------- logging

log()  { echo "[$(basename "$0")] $*"; }
fail() { echo "  FAIL: $*" >&2; TD_FAILED=$((TD_FAILED + 1)); }
pass() { echo "  ok:   $*"; TD_PASSED=$((TD_PASSED + 1)); }

# ------------------------------------------------------------- assertions

# assert_eq <expected> <actual> <description>
assert_eq() {
	if [ "$1" == "$2" ]; then pass "$3"; else fail "$3 (expected '$1', got '$2')"; fi
}

# assert_ne <unexpected> <actual> <description>
assert_ne() {
	if [ "$1" != "$2" ]; then pass "$3"; else fail "$3 (value must not be '$1')"; fi
}

# assert_true <description> <command...>
assert_true() {
	local desc="$1"; shift
	if "$@" >/dev/null 2>&1; then pass "$desc"; else fail "$desc (command failed: $*)"; fi
}

# assert_false <description> <command...>
assert_false() {
	local desc="$1"; shift
	if "$@" >/dev/null 2>&1; then fail "$desc (command unexpectedly succeeded: $*)"; else pass "$desc"; fi
}

# assert_no_kernel_problems: fails if dmesg contains warnings/oops since the module was loaded
assert_no_kernel_problems() {
	local bad
	bad="$(dmesg | grep -E "WARNING:|BUG:|Oops|general protection|Call Trace|RIP: .*tdisk|kernel NULL pointer|soft lockup|hung task|tDisk BUG" | head -5)"
	if [ -z "$bad" ]; then pass "no kernel warnings/oops in dmesg ($1)"; else fail "kernel problems in dmesg ($1): $bad"; fi
}

# --------------------------------------------------------------- cleanup

# on_cleanup <command>: registers a command which is run (in reverse order) on exit
on_cleanup() { TD_CLEANUP_CMDS+=("$1"); }

run_cleanup() {
	local i
	set +e
	for ((i = ${#TD_CLEANUP_CMDS[@]} - 1; i >= 0; i--)); do
		eval "${TD_CLEANUP_CMDS[$i]}" >/dev/null 2>&1
	done
	TD_CLEANUP_CMDS=()
}

finish() {
	run_cleanup
	echo "== $(basename "$0"): $TD_PASSED passed, $TD_FAILED failed"
	[ "$TD_FAILED" -eq 0 ]
}

trap 'run_cleanup' EXIT

# ---------------------------------------------------------------- module

# Loads a freshly built module. An already loaded tdisk module is removed first.
load_module() {
	[ -f "$TD_KO" ] || { echo "Missing $TD_KO. Run make first" >&2; exit 2; }
	unload_module
	dmesg -C
	insmod "$TD_KO" || { fail "insmod failed"; return 1; }
	on_cleanup unload_module
	sleep 0.3
}

unload_module() {
	local d
	for d in /dev/td[0-9]*; do [ -b "$d" ] && td_remove "$d"; done
	if lsmod | grep -q "^tdisk "; then
		rmmod tdisk
	fi
}

# ---------------------------------------------------------------- tdisk

# td <args>: runs the tdisk backend without touching any config file
td() { "$TDISK_BIN" --temporary=yes "$@" 2>&1 | grep -v " DEBUG: \| INFO: "; }

# td_create <blocksize>: creates a new tDisk and prints its device path
td_create() {
	local out dev
	out="$(td add "$1")" || return 1
	dev="$(echo "$out" | grep -o '/dev/td[0-9]*' | head -1)"
	[ -n "$dev" ] || { echo "$out" >&2; return 1; }
	on_cleanup "td_remove $dev"
	echo "$dev"
}

# td_add_disk <tdisk> <file-or-blockdev>
td_add_disk() { td add_disk "$1" "$2" | grep -q "Successfully added"; }

# td_remove <tdisk>: removes a tDisk. udev/blkid may hold the device open for a short time
# after it was used (the driver then correctly answers EBUSY), so the removal is retried.
td_remove() {
	local i
	for i in $(seq 1 20); do
		td remove "$1" | grep -q "removed" && return 0
		[ -b "$1" ] || return 0
		udevadm settle 2>/dev/null
		sleep 0.5
	done
	return 1
}

# td_sector_field <tdisk> <logical sector> <field>: prints a field of get_sector_index
td_sector_field() { td get_sector_index "$1" "$2" | awk -v f="$3" '$1 == f { print $3 }'; }

# td_device_field <tdisk> <device id> <field>
td_device_field() { td get_device_info "$1" "$2" | awk -v f="$3" '$1 == f { print $3 }'; }

# --------------------------------------------------------- fake devices

# Remove leftovers of a previously aborted run
cleanup_stale() {
	local d l
	for d in $(dmsetup ls 2>/dev/null | awk '/^td_test_/ { print $1 }'); do dmsetup remove --retry "$d" 2>/dev/null; done
	for l in $(losetup -a 2>/dev/null | grep "$TD_TEST_DIR" | cut -d: -f1); do losetup -d "$l" 2>/dev/null; done
}
cleanup_stale
mkdir -p "$TD_TEST_DIR"

# make_file <name> <size in MiB>: creates a sparse-free fake disk file and prints the path
make_file() {
	local f="$TD_TEST_DIR/$1"
	dd if=/dev/zero of="$f" bs=1M count="$2" status=none
	on_cleanup "rm -f '$f'"
	echo "$f"
}

# make_loop <name> <size in MiB> [backing directory]: creates a loop device and prints it
make_loop() {
	local f dev
	f="$(make_file "$1" "$2")"
	dev="$(losetup --find --show "$f")"
	on_cleanup "losetup -d $dev"
	echo "$dev"
}

# make_slow_dev <name> <size in MiB> <delay ms>: loop device wrapped by dm-delay
make_slow_dev() {
	local loop sectors
	modprobe dm-delay || return 1
	loop="$(make_loop "$1" "$2")"
	sectors="$(blockdev --getsz "$loop")"
	dmsetup create "td_test_$1" --table "0 $sectors delay $loop 0 $3" || return 1
	on_cleanup "dmsetup remove --retry td_test_$1"
	echo "/dev/mapper/td_test_$1"
}

# checksum helpers
sum_dev() { dd if="$1" bs=1M count="$2" skip="${3:-0}" status=none | sha256sum | cut -d' ' -f1; }
