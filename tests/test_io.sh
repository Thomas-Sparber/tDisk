#!/bin/bash
# Data integrity: raw reads/writes, filesystem on top of a tDisk and
# random verified I/O (fio) while the driver reorganizes sectors.
source "$(dirname "$0")/lib.sh"

load_module
DEV="$(td_create 16384)"
F1="$(make_file io1 12)"
F2="$(make_file io2 40)"
td_add_disk "$DEV" "$F1" && td_add_disk "$DEV" "$F2" || { fail "could not set up tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"
log "tDisk $DEV has $SIZE bytes"

# --- raw write / read back (direct, so the page cache can't hide errors)
head -c 8M /dev/urandom > "$TD_TEST_DIR/pattern"
on_cleanup "rm -f '$TD_TEST_DIR/pattern'"
dd if="$TD_TEST_DIR/pattern" of="$DEV" bs=1M oflag=direct status=none
assert_eq "$(sha256sum < "$TD_TEST_DIR/pattern" | cut -d' ' -f1)" "$(sum_dev "$DEV" 8 | tr -d ' -')" "8MiB written at offset 0 reads back identical (direct)"

# --- data crossing the boundary between two physical devices (first device is ~11 MiB)
dd if="$TD_TEST_DIR/pattern" of="$DEV" bs=1M seek=8 oflag=direct status=none
assert_eq "$(sha256sum < "$TD_TEST_DIR/pattern" | cut -d' ' -f1)" "$(sum_dev "$DEV" 8 8)" "8MiB written at offset 8MiB reads back identical"

# --- unaligned small writes
printf 'tdisk-unaligned-test' | dd of="$DEV" bs=1 seek=1234567 conv=notrunc status=none
assert_eq "tdisk-unaligned-test" "$(dd if="$DEV" bs=1 skip=1234567 count=20 status=none)" "unaligned 20 byte write reads back"

# --- reads crossing the end of the device are cut at the end
assert_eq "4096" "$(dd if="$DEV" bs=4096 skip=$((SIZE / 4096 - 1)) count=2 status=none | wc -c)" "read across the end of the tDisk returns only the last 4096 bytes"

# --- filesystem
mkfs.ext4 -q -F "$DEV"
assert_eq "0" "$?" "mkfs.ext4 succeeds"
MNT="$TD_TEST_DIR/mnt"; mkdir -p "$MNT"
mount "$DEV" "$MNT"
assert_eq "0" "$?" "mount succeeds"
on_cleanup "umount '$MNT'"
head -c 20M /dev/urandom > "$TD_TEST_DIR/fsdata"
on_cleanup "rm -f '$TD_TEST_DIR/fsdata'"
cp "$TD_TEST_DIR/fsdata" "$MNT/fsdata"
sync
echo 3 > /proc/sys/vm/drop_caches
assert_eq "$(sha256sum < "$TD_TEST_DIR/fsdata" | cut -d' ' -f1)" "$(sha256sum < "$MNT/fsdata" | cut -d' ' -f1)" "20MiB file on ext4 reads back identical"
umount "$MNT"
assert_true "fsck.ext4 reports a clean filesystem" fsck.ext4 -fn "$DEV"

# --- fio: random mixed I/O with verification (the verify reads happen after the optimizer got time to move sectors)
if command -v fio >/dev/null; then
	fio --name=verify --filename="$DEV" --rw=randwrite --bs=4k --size=$((SIZE / 2)) --verify=crc32c --do_verify=1 \
		--ioengine=libaio --iodepth=16 --direct=1 --verify_state_save=0 --output=/dev/null
	assert_eq "0" "$?" "fio random write + verify (4k, qd16)"
	fio --name=mixed --filename="$DEV" --rw=randrw --bs=16k --size=$((SIZE / 2)) --verify=crc32c --verify_backlog=512 \
		--ioengine=libaio --iodepth=32 --direct=1 --runtime=15 --time_based --output=/dev/null
	assert_eq "0" "$?" "fio random read/write with verify (16k, qd32, 15s)"
else
	log "fio not installed, skipping fio tests"
fi

td_remove "$DEV"
assert_no_kernel_problems "io"
finish
