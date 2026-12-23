#!/bin/bash
#
# Common helpers for the tDisk integration tests.
#
# The tests need root (loading modules, loop devices, device mapper) and
# a built kernel module and backend. They only use temporary files in
# $TD_TEST_DIR (default: /tmp/tdisk-tests) and never touch real disks.
#
# Environment:
#   TD_KO        kernel module to test (default: kernel_module/tdisk.ko)
#   TD_TEST_DIR  directory for the fake disks (default /var/tmp/tdisk-tests;
#                /tmp is often a small tmpfs)
#

TD_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TD_KO="${TD_KO:-$TD_ROOT/kernel_module/tdisk.ko}"
TDISK_BIN="$TD_ROOT/backend/tdisk"
TD_FILEDISK="$TD_ROOT/backend/plugins/filedisk/filedisk"
TD_TEST_DIR="${TD_TEST_DIR:-/var/tmp/tdisk-tests}"

TD_FAILED=0
TD_PASSED=0

if [ "$(id -u)" -ne 0 ]; then
	echo "The tests must be run as root (e.g. sudo $0)" >&2
	exit 2
fi

mkdir -p "$TD_TEST_DIR"

# Cleanup commands are stored in a file, so helpers which run in a
# subshell (e.g. DEV="$(td_create 16384)") can register them as well.
# $$ is the PID of the test script, also in subshells.
TD_CLEANUP_FILE="$TD_TEST_DIR/.cleanup.$$"
TD_PLUGIN_FILE="$TD_TEST_DIR/.plugins.$$"
: > "$TD_CLEANUP_FILE"
: > "$TD_PLUGIN_FILE"

# ---------------------------------------------------------------- logging

log()  { echo "[$(basename "$0")] $*"; }
fail() { echo "  FAIL: $*" >&2; TD_FAILED=$((TD_FAILED + 1)); }
pass() { echo "  ok:   $*"; TD_PASSED=$((TD_PASSED + 1)); }
skip() { echo "  skip: $*"; }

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
	bad="$(dmesg | grep -E "WARNING:|BUG:|Oops|general protection|Call Trace|RIP: .*tdisk|kernel NULL pointer|soft lockup|hung task|tDisk BUG|UBSAN|KASAN" | head -5)"
	if [ -z "$bad" ]; then pass "no kernel warnings/oops in dmesg ($1)"; else fail "kernel problems in dmesg ($1): $bad"; fi
}

# --------------------------------------------------------------- cleanup

# on_cleanup <command>: registers a command which is run (in reverse order) on exit
on_cleanup() { echo "$1" >> "$TD_CLEANUP_FILE"; }

run_cleanup() {
	local cmd
	set +e
	[ -f "$TD_CLEANUP_FILE" ] || return 0
	while IFS= read -r cmd; do
		eval "$cmd" >/dev/null 2>&1
	done < <(tac "$TD_CLEANUP_FILE")
	rm -f "$TD_CLEANUP_FILE" "$TD_PLUGIN_FILE"
}

finish() {
	run_cleanup
	echo "== $(basename "$0"): $TD_PASSED passed, $TD_FAILED failed"
	[ "$TD_FAILED" -eq 0 ]
}

trap 'run_cleanup' EXIT

# ---------------------------------------------------------------- module

# Loads the module. An already loaded tdisk module is removed first.
load_module() {
	[ -f "$TD_KO" ] || { echo "Missing $TD_KO. Run make first" >&2; exit 2; }
	unload_module
	dmesg -C
	insmod "$TD_KO" || { fail "insmod failed"; return 1; }
	on_cleanup unload_module
	sleep 0.3
	# Plugins have to register again with the new module
	restart_plugins
}

unload_module() {
	local d
	for d in /dev/td[0-9]*; do [ -b "$d" ] && td_remove "$d"; done
	if lsmod | grep -q "^tdisk "; then
		rmmod tdisk
	fi
}

# td_has <feature>: checks whether the loaded module was built with the feature
# (see /sys/module/tdisk/parameters/features, e.g. files, plugins, move_sectors)
td_has() { grep -qw "$1" /sys/module/tdisk/parameters/features 2>/dev/null; }

# require <feature...>: skips the whole test if the module lacks one of the features
require() {
	local f
	for f in "$@"; do
		if ! td_has "$f"; then
			skip "module is built without '$f'"
			finish
			exit $?
		fi
	done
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

# td_add_disk <tdisk> <file, blockdev or plugin name>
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

# ---------------------------------------------------------------- parity
# td_par_field <tdisk> <field>: prints a field of parity_status
td_par_field() { td parity_status "$1" | awk -v f="$2" '$1 == f { print $3 }'; }
# wait_parity_idle <tdisk> [timeout in s]: waits until the background work of the parity is finished
# (no dirty stripes, nothing to put into stripes or to merge)
wait_parity_idle() {
	local i
	for i in $(seq 1 $(( ${2:-60} * 2 ))); do
		[ "$(td_par_field "$1" work_pending)" == "0" ] && [ "$(td_par_field "$1" dirty_groups)" == "0" ] && return 0
		sleep 0.5
	done
	return 1
}
# --------------------------------------------------------- fake devices

# Remove leftovers of a previously aborted run
cleanup_stale() {
	local d l
	for d in $(dmsetup ls 2>/dev/null | awk '/^td_test_/ { print $1 }'); do dmsetup remove --retry "$d" 2>/dev/null; done
	for l in $(losetup -a 2>/dev/null | grep "$TD_TEST_DIR" | cut -d: -f1); do losetup -d "$l" 2>/dev/null; done
	pkill -f "$TD_FILEDISK" 2>/dev/null
	find "$TD_TEST_DIR" -maxdepth 1 -name '.cleanup.*' -o -maxdepth 1 -name '.plugins.*' | while read -r f; do
		[ -d "/proc/${f##*.}" ] || rm -f "$f"
	done
}
cleanup_stale

# make_file <name> <size in MiB>: creates a fake disk file and prints the path
make_file() {
	local f="$TD_TEST_DIR/$1"
	dd if=/dev/zero of="$f" bs=1M count="$2" status=none
	on_cleanup "rm -f '$f'"
	echo "$f"
}

# make_loop <name> <size in MiB>: creates a loop device and prints it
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

# wait_plugin <name>: waits until the plugin is ready
wait_plugin() {
	local i
	if [ "${TDISK_PLUGIN_TRANSPORT:-ublk}" == "ublk" ]; then
		# ublk plugins create a symlink when the block device is ready
		for i in $(seq 1 100); do [ -b "/run/tdisk/plugins/$1" ] && return 0; sleep 0.1; done
		return 1
	fi
	sleep 0.5
}

# start_plugin <name> <file> <delay us>: starts a filedisk plugin
start_plugin() {
	(cd "$(dirname "$TD_FILEDISK")" && exec "$TD_FILEDISK" "$1" "$2" "$3") \
		> "$TD_TEST_DIR/plugin-$1.log" 2>&1 < /dev/null &
	echo "$1 $2 $3 $! ${TDISK_PLUGIN_TRANSPORT:-ublk}" >> "$TD_PLUGIN_FILE"
	wait_plugin "$1"
}

# stop_plugins: stops all filedisk plugins of this test and waits until they are gone
stop_plugins() {
	local name file delay pid transport i
	while read -r name file delay pid transport; do kill "$pid" 2>/dev/null; done < "$TD_PLUGIN_FILE"
	while read -r name file delay pid transport; do
		for i in $(seq 1 50); do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
	done < "$TD_PLUGIN_FILE"
}

# restart_plugins: restarts all filedisk plugins (needed after the module was reloaded)
restart_plugins() {
	local name file delay pid transport list
	[ -s "$TD_PLUGIN_FILE" ] || return 0
	list="$(cat "$TD_PLUGIN_FILE")"
	stop_plugins
	: > "$TD_PLUGIN_FILE"
	while read -r name file delay pid transport; do
		TDISK_PLUGIN_TRANSPORT="$transport" start_plugin "$name" "$file" "$delay"
	done <<< "$list"
}

# make_dev <name> <size in MiB> [delay in us]: creates an internal device and prints
# what has to be passed to td_add_disk. This is a file if the module supports files,
# otherwise a netlink filedisk plugin (which stores its data in a file) is started.
make_dev() {
	local f
	f="$(make_file "$1" "$2")"
	if td_has files; then
		echo "$f"
	else
		# Without files (and therefore without block devices) only netlink plugins work
		[ -x "$TD_FILEDISK" ] || { echo "filedisk plugin not built" >&2; return 1; }
		TDISK_PLUGIN_TRANSPORT=netlink start_plugin "td_$1" "$f" "${3:-0}"
		on_cleanup stop_plugins
		echo "td_$1"
	fi
}

# checksum helpers
sum_dev() { dd if="$1" bs=1M count="$2" skip="${3:-0}" status=none | sha256sum | cut -d' ' -f1; }
