#!/bin/bash
# The indices and the header are stored on the internal devices. After removing
# the tDisk (or unloading the module) and re-adding the same devices, the content
# must be identical, even if the optimizer moved sectors around in the meantime.
source "$(dirname "$0")/lib.sh"

load_module
D1="$(make_dev p1 12)"
D2="$(make_dev p2 30)"

DEV="$(td_create 16384)"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || { fail "could not set up tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"
MAX="$(td get_max_sectors "$DEV" | tail -1)"

head -c $((SIZE - 1048576)) /dev/urandom > "$TD_TEST_DIR/persist-data"
on_cleanup "rm -f '$TD_TEST_DIR/persist-data'"
dd if="$TD_TEST_DIR/persist-data" of="$DEV" bs=1M oflag=direct status=none
EXPECTED="$(sha256sum < "$TD_TEST_DIR/persist-data" | cut -d' ' -f1)"
LEN=$((SIZE - 1048576))
read_sum() { dd if="$DEV" bs=4096 count=$((LEN / 4096)) iflag=direct status=none | sha256sum | cut -d' ' -f1; }
assert_eq "$EXPECTED" "$(read_sum)" "data identical before removing the tDisk"

# give the optimizer a chance to reorganize sectors (it only works when idle)
sleep 8
assert_eq "$EXPECTED" "$(read_sum)" "data identical after idle optimization"

# --- remove tDisk, keep module
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || fail "re-adding devices failed"
assert_eq "$SIZE" "$(blockdev --getsize64 "$DEV")" "size is restored after re-adding the devices"
assert_eq "$MAX" "$(td get_max_sectors "$DEV" | tail -1)" "index size is restored after re-adding the devices"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after remove + re-add"

# --- different order of adding the devices must still work (header contains the disk index)
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$D2" && td_add_disk "$DEV" "$D1" || fail "re-adding devices in other order failed"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after re-adding in reverse order"

# --- I/O is refused while not all devices are present, and works again afterwards
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$D2" || fail "adding the second device alone failed"
assert_false "I/O fails while a device is missing" dd if="$DEV" of=/dev/null bs=1M count=$((LEN / 1048576)) iflag=direct status=none
td_add_disk "$DEV" "$D1" || fail "adding the missing device failed"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after the missing device was added"

# --- unload the module with an existing tDisk -> reload
td_remove "$DEV"
sleep 0.5
unload_module
load_module
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || fail "re-adding devices after module reload failed"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after module reload"

td_remove "$DEV"
assert_no_kernel_problems "persist"
finish
