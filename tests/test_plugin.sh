#!/bin/bash
# Plugins, with every available transport:
#  - ublk: the plugin is a block device (needs ublk_drv and a module with files)
#  - netlink: the old interface (needs a module built with TD_NETLINK)
# For each transport:
#  - the blackhole plugin (discards writes, reads zeros) as a large device
#  - the filedisk plugin (stores data in a file) for data integrity,
#    also with a slow plugin and after restarting the plugins
#  - file + plugin mixed with fio
#  - a vanished plugin leads to a clean error
source "$(dirname "$0")/lib.sh"

load_module

BH_DIR="$TD_ROOT/backend/plugins/blackhole"
[ -x "$BH_DIR/blackhole" ] || { fail "blackhole plugin not built"; finish; exit 1; }
[ -x "$TD_FILEDISK" ] || { fail "filedisk plugin not built"; finish; exit 1; }

TRANSPORTS=()
td_has files && modprobe ublk_drv 2>/dev/null && TRANSPORTS+=(ublk)
td_has plugins && TRANSPORTS+=(netlink)
[ ${#TRANSPORTS[@]} -gt 0 ] || { skip "no plugin transport available (needs ublk_drv + files, or netlink)"; finish; exit 0; }
log "transports: ${TRANSPORTS[*]}"

for T in "${TRANSPORTS[@]}"; do
	export TDISK_PLUGIN_TRANSPORT=$T
	log "---------------- transport $T"

	# ------------------------------------------------------------ blackhole
	(cd "$BH_DIR" && exec ./blackhole $((64 * 1024 * 1024))) > "$TD_TEST_DIR/blackhole-$T.log" 2>&1 < /dev/null &
	BH_PID=$!
	on_cleanup "kill $BH_PID"
	wait_plugin blackhole
	assert_true "$T: blackhole plugin is running" kill -0 "$BH_PID"

	DEV="$(td_create 16384)"
	# a file, or a netlink filedisk plugin if the module has no file support
	D1="$(make_dev pl-$T 10)"
	assert_true "$T: adding a first device succeeds" td_add_disk "$DEV" "$D1"
	SIZE1="$(blockdev --getsize64 "$DEV")"
	assert_true "$T: adding the blackhole plugin succeeds" td_add_disk "$DEV" blackhole
	SIZE2="$(blockdev --getsize64 "$DEV")"
	assert_eq "1" "$(( SIZE2 > SIZE1 + 50 * 1024 * 1024 ))" "$T: capacity grew by ~64 MiB through the plugin ($SIZE1 -> $SIZE2)"

	assert_true "$T: writing across both devices succeeds" \
		timeout 60 dd if=/dev/urandom of="$DEV" bs=1M count=$((SIZE2 / 1048576)) oflag=direct status=none
	assert_true "$T: reading the whole tDisk succeeds" \
		timeout 60 dd if="$DEV" of=/dev/null bs=1M iflag=direct status=none

	# a vanished plugin must lead to a clean error, not to a hang or oops
	td_remove "$DEV"
	kill "$BH_PID"; wait "$BH_PID" 2>/dev/null
	assert_false "$T: plugin removed its symlink when it stopped" test -e "/run/tdisk/plugins/blackhole"
	sleep 0.5
	DEV="$(td_create 16384)"
	assert_false "$T: adding the plugin fails while it is not running" td_add_disk "$DEV" blackhole
	td_remove "$DEV"

	# ------------------------------------------------------------ filedisk: data integrity
	F1="$(make_file fd1-$T 16)"
	F2="$(make_file fd2-$T 24)"
	start_plugin "td_fd1_$T" "$F1" 0
	start_plugin "td_fd2_$T" "$F2" 2000	# 2ms delay -> slow device
	on_cleanup stop_plugins

	DEV="$(td_create 16384)"
	assert_true "$T: adding the fast filedisk plugin succeeds" td_add_disk "$DEV" "td_fd1_$T"
	assert_true "$T: adding the slow filedisk plugin succeeds" td_add_disk "$DEV" "td_fd2_$T"
	SIZE="$(blockdev --getsize64 "$DEV")"
	head -c $((SIZE / 1048576 * 1048576)) /dev/urandom > "$TD_TEST_DIR/plugin-data"
	on_cleanup "rm -f '$TD_TEST_DIR/plugin-data'"
	EXPECTED="$(sha256sum < "$TD_TEST_DIR/plugin-data" | cut -d' ' -f1)"
	dd if="$TD_TEST_DIR/plugin-data" of="$DEV" bs=1M oflag=direct status=none
	read_sum() { dd if="$DEV" bs=1M count=$((SIZE / 1048576)) iflag=direct status=none | sha256sum | cut -d' ' -f1; }
	assert_eq "$EXPECTED" "$(read_sum)" "$T: data written to plugin devices reads back identical"

	if td_has measure_ping_performance || td_has measure_performance; then
		P1="$(td_device_field "$DEV" 1 avg_read_time_cycles)"
		P2="$(td_device_field "$DEV" 2 avg_read_time_cycles)"
		assert_eq "1" "$(echo "$P2 > $P1" | bc)" "$T: the delayed plugin is measured as slower ($P1 < $P2)"
	fi

	# the data survives removing the tDisk and restarting the plugins
	td_remove "$DEV"
	sleep 0.5
	restart_plugins
	DEV="$(td_create 16384)"
	td_add_disk "$DEV" "td_fd1_$T" && td_add_disk "$DEV" "td_fd2_$T" || fail "$T: re-adding the plugins failed"
	assert_eq "$EXPECTED" "$(read_sum)" "$T: data identical after re-adding the restarted plugins"
	td_remove "$DEV"

	# mixed: file device + plugin device
	if td_has files && command -v fio >/dev/null; then
		F3="$(make_file mixed-file-$T 12)"
		F4="$(make_file mixed-plugin-$T 12)"
		start_plugin "td_mixed_$T" "$F4" 0
		DEV="$(td_create 16384)"
		td_add_disk "$DEV" "$F3" && td_add_disk "$DEV" "td_mixed_$T" || fail "$T: adding file + plugin failed"
		fio --name=mixed --filename="$DEV" --rw=randwrite --bs=4k --size=$(( $(blockdev --getsize64 "$DEV") / 2 )) \
			--verify=crc32c --do_verify=1 --ioengine=libaio --iodepth=8 --direct=1 --verify_state_save=0 --output=/dev/null
		assert_eq "0" "$?" "$T: fio random write + verify on a file and a plugin device"
		td_remove "$DEV"
	fi

	# ublk: stopping a plugin while I/O is running on its block device must not hang
	# (the plugin has to answer the requests while the kernel removes the device)
	if [ "$T" == "ublk" ]; then
		F5="$(make_file stop-$T 32)"
		start_plugin "td_stop_$T" "$F5" 500
		UB="$(readlink -f "/run/tdisk/plugins/td_stop_$T")"
		dd if="$UB" of=/dev/null bs=64k iflag=direct status=none 2>/dev/null &
		DD_PID=$!
		sleep 1
		STOP_PID="$(awk -v n="td_stop_$T" '$1 == n { print $4 }' "$TD_PLUGIN_FILE")"
		kill "$STOP_PID"
		for i in $(seq 1 100); do kill -0 "$STOP_PID" 2>/dev/null || break; sleep 0.1; done
		assert_false "$T: plugin stops within 10s while I/O is running on its device" kill -0 "$STOP_PID"
		kill "$DD_PID" 2>/dev/null; wait "$DD_PID" 2>/dev/null
		assert_false "$T: the block device of the stopped plugin is gone" test -b "$UB"
	fi

	stop_plugins
	: > "$TD_PLUGIN_FILE"
done
unset TDISK_PLUGIN_TRANSPORT

assert_no_kernel_problems "plugin"
finish
