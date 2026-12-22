#!/bin/bash
# Module lifecycle, tDisk creation/removal, capacity, parameter validation
# and the device statistics.
source "$(dirname "$0")/lib.sh"

load_module
assert_true "control device exists" test -c /dev/td-control
log "module features: $(cat /sys/module/tdisk/parameters/features)"
assert_ne "" "$(cat /sys/module/tdisk/parameters/features)" "module reports its features"
if td_has files; then
	assert_eq "N" "$(cat /sys/module/tdisk/parameters/direct_io 2>/dev/null)" "direct I/O for block devices is off by default"
fi
if td_has move_sectors; then
	assert_eq "4" "$(cat /sys/module/tdisk/parameters/hysteresis 2>/dev/null)" "optimizer hysteresis parameter exists (default 4)"
fi

# --- invalid parameters are rejected
assert_false "blocksize 0 is rejected" "$TDISK_BIN" --temporary=yes add 0
assert_false "blocksize not multiple of 4096 is rejected" "$TDISK_BIN" --temporary=yes add 5000

# --- create and look at an empty tDisk
DEV="$(td_create 16384)"
assert_true "tDisk block device was created ($DEV)" test -b "$DEV"
assert_eq "0" "$(blockdev --getsize64 "$DEV")" "empty tDisk has size 0"
assert_eq "0" "$(td get_internal_devices_count "$DEV" | tail -1)" "empty tDisk has no internal devices"
assert_eq "0" "$(dd if="$DEV" bs=4096 count=1 iflag=direct status=none | wc -c)" "reading an empty tDisk returns no data"
assert_false "writing to an empty tDisk fails" dd if=/dev/zero of="$DEV" bs=4096 count=1 oflag=direct status=none

# --- add a device, capacity must become (almost) the device size
D1="$(make_dev d1 10)"
assert_true "adding first device succeeds" td_add_disk "$DEV" "$D1"
SIZE1="$(blockdev --getsize64 "$DEV")"
[ "$SIZE1" -gt $((8 * 1024 * 1024)) ] && [ "$SIZE1" -le $((10 * 1024 * 1024)) ]
assert_eq "0" "$?" "capacity after 10MiB device is between 8 and 10 MiB ($SIZE1)"
assert_eq "$((SIZE1 % 512))" "0" "capacity is a multiple of 512"

# --- add a second device, capacity must grow by (almost) its size
D2="$(make_dev d2 20)"
assert_true "adding second device succeeds" td_add_disk "$DEV" "$D2"
SIZE2="$(blockdev --getsize64 "$DEV")"
[ "$SIZE2" -gt $((SIZE1 + 17 * 1024 * 1024)) ]
assert_eq "0" "$?" "capacity grew by ~20 MiB ($SIZE1 -> $SIZE2)"
assert_eq "2" "$(td get_internal_devices_count "$DEV" | tail -1)" "two internal devices"

# --- get_all_sector_indices: one entry per logical sector, access_sorted_index is a permutation
MAXS="$(td get_max_sectors "$DEV" | tail -1)"
td get_all_sector_indices "$DEV" > "$TD_TEST_DIR/all-indices"
on_cleanup "rm -f '$TD_TEST_DIR/all-indices'"
assert_eq "$MAXS" "$(grep -c '^logical_sector' "$TD_TEST_DIR/all-indices")" "get_all_sector_indices returns max_sectors ($MAXS) entries"
assert_eq "$MAXS" "$(awk '$1 == "access_sorted_index" { print $3 }' "$TD_TEST_DIR/all-indices" | sort -un | awk 'NR - 1 == $1 { n++ } END { print n + 0 }')" "access_sorted_index is a permutation of 0..max_sectors-1"

# --- the tDisk cannot be added to itself
assert_false "adding tDisk to itself is rejected" td_add_disk "$DEV" "$DEV"

# --- the block layer reports a write cache so flushes reach the driver
assert_eq "write back" "$(cat /sys/block/$(basename "$DEV")/queue/write_cache)" "queue advertises a write cache"

# --- statistics: bytes and performance values
dd if=/dev/urandom of="$DEV" bs=1M count=4 oflag=direct status=none
dd if="$DEV" of=/dev/null bs=1M count=4 iflag=direct status=none
W1="$(td_device_field "$DEV" 1 bytes_written)"; W2="$(td_device_field "$DEV" 2 bytes_written)"
assert_eq "1" "$(( (W1 + W2) >= 4 * 1024 * 1024 ))" "written bytes are counted ($W1 + $W2)"
READ_PERF="$(td_device_field "$DEV" 1 avg_read_time_cycles)"
WRITE_PERF="$(td_device_field "$DEV" 1 avg_write_time_cycles)"
if td_has measure_ping_performance || td_has measure_performance; then
	assert_eq "1" "$(echo "$READ_PERF > 0" | bc)" "read performance is measured ($READ_PERF)"
else
	assert_eq "1" "$(echo "$READ_PERF == 0" | bc)" "read performance is not measured without measurement features"
fi
if td_has measure_performance; then
	assert_eq "1" "$(echo "$WRITE_PERF > 0" | bc)" "write performance is measured for every request ($WRITE_PERF)"
else
	assert_eq "1" "$(echo "$WRITE_PERF == 0" | bc)" "write performance is only measured with measure_performance"
fi

# --- device removal (module must be unloadable afterwards)
td_remove "$DEV"
sleep 0.5
assert_false "device node is gone after remove" test -b "$DEV"

# --- an empty tDisk can be removed (the worker thread must be stopped as well)
DEV="$(td_create 16384)"
td_remove "$DEV"
assert_false "empty tDisk can be removed" test -b "$DEV"

unload_module
assert_false "module can be unloaded" bash -c 'lsmod | grep -q "^tdisk "'
assert_no_kernel_problems "basic"

finish
