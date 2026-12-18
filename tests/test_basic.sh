#!/bin/bash
# Module lifecycle, tDisk creation/removal, capacity and parameter validation.
source "$(dirname "$0")/lib.sh"

load_module
assert_true "control device exists" test -c /dev/td-control

# --- invalid parameters are rejected
assert_false "blocksize 0 is rejected" "$TDISK_BIN" --temporary=yes add 0
assert_false "blocksize not multiple of 4096 is rejected" "$TDISK_BIN" --temporary=yes add 5000

# --- create and look at an empty tDisk
DEV="$(td_create 16384)"
assert_true "tDisk block device was created ($DEV)" test -b "$DEV"
assert_eq "0" "$(blockdev --getsize64 "$DEV")" "empty tDisk has size 0"
assert_eq "0" "$(td get_internal_devices_count "$DEV" | tail -1)" "empty tDisk has no internal devices"

# --- add a device, capacity must become (almost) the device size
F1="$(make_file d1 10)"
assert_true "adding first file succeeds" td_add_disk "$DEV" "$F1"
SIZE1="$(blockdev --getsize64 "$DEV")"
[ "$SIZE1" -gt $((8 * 1024 * 1024)) ] && [ "$SIZE1" -le $((10 * 1024 * 1024)) ]
assert_eq "0" "$?" "capacity after 10MiB file is between 8 and 10 MiB ($SIZE1)"
assert_eq "$((SIZE1 % 512))" "0" "capacity is a multiple of 512"

# --- add a second device, capacity must grow by (almost) its size
F2="$(make_file d2 20)"
assert_true "adding second file succeeds" td_add_disk "$DEV" "$F2"
SIZE2="$(blockdev --getsize64 "$DEV")"
[ "$SIZE2" -gt $((SIZE1 + 17 * 1024 * 1024)) ]
assert_eq "0" "$?" "capacity grew by ~20 MiB ($SIZE1 -> $SIZE2)"
assert_eq "2" "$(td get_internal_devices_count "$DEV" | tail -1)" "two internal devices"

# --- the same file cannot be added twice / tDisk cannot be added to itself
assert_false "adding tDisk to itself is rejected" td_add_disk "$DEV" "$DEV"

# --- the block layer reports a write cache so flushes reach the driver
assert_eq "write back" "$(cat /sys/block/$(basename "$DEV")/queue/write_cache)" "queue advertises a write cache"

# --- device removal (module must be unloadable afterwards)
td_remove "$DEV"
sleep 0.5
assert_false "device node is gone after remove" test -b "$DEV"
unload_module
assert_false "module can be unloaded" bash -c 'lsmod | grep -q "^tdisk "'
assert_no_kernel_problems "basic"

finish
