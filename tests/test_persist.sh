#!/bin/bash
# The indices and the header are stored on the physical devices. After removing
# the tDisk (or unloading the module) and re-adding the same devices, the content
# must be identical, even if the optimizer moved sectors around in the meantime.
source "$(dirname "$0")/lib.sh"

load_module
F1="$(make_file p1 12)"
F2="$(make_file p2 30)"

DEV="$(td_create 16384)"
td_add_disk "$DEV" "$F1" && td_add_disk "$DEV" "$F2" || { fail "could not set up tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"

head -c $((SIZE - 1048576)) /dev/urandom > "$TD_TEST_DIR/persist-data"
on_cleanup "rm -f '$TD_TEST_DIR/persist-data'"
dd if="$TD_TEST_DIR/persist-data" of="$DEV" bs=1M oflag=direct status=none
EXPECTED="$(sha256sum < "$TD_TEST_DIR/persist-data" | cut -d' ' -f1)"
LEN=$((SIZE - 1048576))
read_sum() { dd if="$DEV" bs=4096 count=$((LEN / 4096)) status=none | sha256sum | cut -d' ' -f1; }
assert_eq "$EXPECTED" "$(read_sum)" "data identical before removing the tDisk"

# give the optimizer a chance to reorganize sectors (it only works when idle)
sleep 8
assert_eq "$EXPECTED" "$(read_sum)" "data identical after idle optimization"

# --- remove tDisk, keep module
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$F1" && td_add_disk "$DEV" "$F2" || fail "re-adding devices failed"
assert_eq "$SIZE" "$(blockdev --getsize64 "$DEV")" "size is restored after re-adding the devices"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after remove + re-add"

# --- different order of adding the devices must still work (header contains the disk index)
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$F2" && td_add_disk "$DEV" "$F1" || fail "re-adding devices in other order failed"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after re-adding in reverse order"

# --- unload the module with an existing tDisk -> reload
td_remove "$DEV"
sleep 0.5
unload_module
load_module
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$F1" && td_add_disk "$DEV" "$F2" || fail "re-adding devices after module reload failed"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after module reload"

td_remove "$DEV"
assert_no_kernel_problems "persist"
finish
