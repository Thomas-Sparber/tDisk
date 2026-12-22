#!/bin/bash
# Operations which modify the tDisk or read its internal state while I/O is
# running. fio writes and verifies random data the whole time, in parallel:
#  - the debug ioctls (get_all_sector_indices, get_sector_index,
#    clear_access_count, get_device_info) are called in a loop
#  - a large device is added, which grows the sector index (the header
#    sectors of the existing devices are moved)
#  - the added device is removed again
source "$(dirname "$0")/lib.sh"
command -v fio >/dev/null || { skip "fio not installed"; finish; exit 0; }

load_module
DEV="$(td_create 16384)"
D1="$(make_dev c1 12)"
D2="$(make_dev c2 30)"
D3="$(make_dev c3 200)"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || { fail "could not set up tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"
MAX_BEFORE="$(td get_max_sectors "$DEV" | tail -1)"
FIO_SIZE=$((SIZE / 2 / 1048576 * 1048576))

fio --name=concurrent --filename="$DEV" --rw=randrw --bs=4k --size=$FIO_SIZE --verify=crc32c --verify_backlog=256 \
	--ioengine=libaio --iodepth=16 --direct=1 --runtime=45 --time_based --verify_state_save=0 \
	--output="$TD_TEST_DIR/fio-concurrency.log" &
FIO_PID=$!
on_cleanup "kill $FIO_PID"

# debug ioctls in a loop
(
	end=$((SECONDS + 40))
	while [ $SECONDS -lt $end ]; do
		td get_all_sector_indices "$DEV" > /dev/null
		td get_sector_index "$DEV" $((RANDOM % 500)) > /dev/null
		td get_device_info "$DEV" 1 > /dev/null
		td clear_access_count "$DEV" > /dev/null
	done
) &
IOCTL_PID=$!
on_cleanup "kill $IOCTL_PID"

sleep 8
assert_true "adding a large device while I/O is running succeeds" td_add_disk "$DEV" "$D3"
MAX_AFTER="$(td get_max_sectors "$DEV" | tail -1)"
log "index size: $MAX_BEFORE -> $MAX_AFTER sectors"
assert_eq "1" "$(( MAX_AFTER > MAX_BEFORE ))" "the sector index grew"
assert_eq "1" "$(( $(blockdev --getsize64 "$DEV") > SIZE ))" "the capacity grew"

sleep 12
assert_true "removing the added device while I/O is running succeeds" bash -c "! '$TDISK_BIN' --temporary=yes remove_disk '$DEV' 3 2>&1 | grep -qi error"
assert_eq "2" "$(td get_internal_devices_count "$DEV" | tail -1)" "two devices left after removing"

wait "$FIO_PID"
FIO_RC=$?
assert_eq "0" "$FIO_RC" "fio verified all data while the tDisk was modified (see fio-concurrency.log)"
[ "$FIO_RC" -eq 0 ] || tail -20 "$TD_TEST_DIR/fio-concurrency.log"
wait "$IOCTL_PID"

td_remove "$DEV"
assert_no_kernel_problems "concurrency"
finish
