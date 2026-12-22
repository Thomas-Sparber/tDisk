#!/bin/bash
# Data integrity: raw reads/writes, writes across logical sector and device
# boundaries, filesystem on top of a tDisk and random verified I/O (fio)
# while the driver reorganizes sectors.
source "$(dirname "$0")/lib.sh"

load_module
DEV="$(td_create 16384)"
D1="$(make_dev io1 12)"
D2="$(make_dev io2 40)"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || { fail "could not set up tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"
BS=16384
log "tDisk $DEV has $SIZE bytes"

PAT="$TD_TEST_DIR/pattern"
head -c 8M /dev/urandom > "$PAT"
on_cleanup "rm -f '$PAT'"
PATSUM="$(sha256sum < "$PAT" | cut -d' ' -f1)"

# --- raw write / read back (direct, so the page cache can't hide errors)
dd if="$PAT" of="$DEV" bs=1M oflag=direct status=none
assert_eq "$PATSUM" "$(sum_dev "$DEV" 8)" "8MiB written at offset 0 reads back identical (direct)"

# --- data crossing the boundary between two physical devices (first device is ~11 MiB)
dd if="$PAT" of="$DEV" bs=1M seek=8 oflag=direct status=none
assert_eq "$PATSUM" "$(sum_dev "$DEV" 8 8)" "8MiB written at offset 8MiB reads back identical"

# --- a single 4 KiB write which crosses the boundary of two logical sectors.
# The two logical sectors are stored at different physical positions, so the
# driver has to split the segment. It is verified with sector aligned reads.
dd if=/dev/zero of="$DEV" bs=1M oflag=direct status=none 2>/dev/null
K="$(td get_all_sector_indices "$DEV" | awk -v max=$((SIZE / BS - 1)) '
	$1 == "logical_sector" { l = $3 }
	$1 == "disk" { d[l] = $3 }
	$1 == "sector" { s[l] = $3 }
	END { for(k = 0; k < max; k++) if(d[k] != d[k+1] || s[k+1] != s[k] + 1) { print k; exit } }')"
assert_ne "" "$K" "found two logical sectors which are not physically adjacent"
K=${K:-0}
dd if="$PAT" of="$DEV" bs=4096 count=1 seek=$(( (K + 1) * BS - 512)) oflag=direct,seek_bytes status=none
ACTUAL_SUM="$(dd if="$DEV" bs=$BS skip="$K" count=2 iflag=direct status=none | sha256sum | cut -d' ' -f1)"
EXPECTED_SUM="$( { head -c $((BS - 512)) /dev/zero; head -c 4096 "$PAT"; head -c $((BS + 512 - 4096)) /dev/zero; } | sha256sum | cut -d' ' -f1)"
assert_eq "$EXPECTED_SUM" "$ACTUAL_SUM" "a 4KiB write across a logical sector boundary lands in both sectors"

# --- unaligned small writes through the page cache
printf 'tdisk-unaligned-test' | dd of="$DEV" bs=1 seek=1234567 conv=notrunc status=none
sync
echo 3 > /proc/sys/vm/drop_caches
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
		--ioengine=libaio --iodepth=32 --direct=1 --runtime=15 --time_based --verify_state_save=0 --output=/dev/null
	assert_eq "0" "$?" "fio random read/write with verify (16k, qd32, 15s)"
	fio --name=unaligned --filename="$DEV" --rw=randwrite --bs=4k --offset_align=512 --blockalign=512 --size=$((SIZE / 4)) \
		--verify=crc32c --do_verify=1 --ioengine=libaio --iodepth=8 --direct=1 --verify_state_save=0 --output=/dev/null
	assert_eq "0" "$?" "fio random write + verify with 512 byte aligned offsets"
else
	log "fio not installed, skipping fio tests"
fi

td_remove "$DEV"
assert_no_kernel_problems "io"
finish
