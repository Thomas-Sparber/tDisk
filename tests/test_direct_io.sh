#!/bin/bash
# Module parameter direct_io: block devices are accessed without their own
# page cache. Checks that
#  - without direct_io, data read through the tDisk is cached a second time
#    in the page cache of the internal block devices ("Buffers" in /proc/meminfo)
#  - with direct_io this double caching doesn't happen
#  - data integrity (fio verify, filesystem, remove/re-add) with direct_io
#  - files (no block devices) keep working with direct_io
source "$(dirname "$0")/lib.sh"

load_module
require files
[ -f /sys/module/tdisk/parameters/direct_io ] || { skip "module has no direct_io parameter"; finish; exit 0; }
on_cleanup "echo N > /sys/module/tdisk/parameters/direct_io"

buffers_kib() { awk '/^Buffers:/ { print $2 }' /proc/meminfo; }

# double_cache_mib <direct_io Y/N>: MiB which were added to the page cache of the
# internal block devices when reading 64 MiB through the tDisk
double_cache_mib() {
	local dev l1 l2 b0 b1
	echo "$1" > /sys/module/tdisk/parameters/direct_io
	l1="$(make_loop dio1_$1 48)"; l2="$(make_loop dio2_$1 48)"
	dev="$(td_create 16384)"
	td_add_disk "$dev" "$l1" && td_add_disk "$dev" "$l2" || { echo "setup failed" >&2; return 1; }
	dd if=/dev/urandom of="$dev" bs=1M count=64 oflag=direct status=none
	sync; echo 3 > /proc/sys/vm/drop_caches
	b0="$(buffers_kib)"
	dd if="$dev" of=/dev/null bs=1M count=64 iflag=direct status=none
	b1="$(buffers_kib)"
	td_remove "$dev"
	echo $(( (b1 - b0) / 1024 ))
}

CACHED_BUFFERED="$(double_cache_mib N)"
CACHED_DIRECT="$(double_cache_mib Y)"
log "page cache of the internal devices after reading 64 MiB: buffered=${CACHED_BUFFERED} MiB, direct=${CACHED_DIRECT} MiB"
if td_has async_operations; then
	# asynchronous operations always use direct I/O for block devices
	assert_eq "1" "$(( CACHED_BUFFERED < 8 ))" "async operations always use direct I/O for block devices"
else
	assert_eq "1" "$(( CACHED_BUFFERED > 40 ))" "without direct_io the data is cached by the internal devices"
fi
assert_eq "1" "$(( CACHED_DIRECT < 8 ))" "with direct_io the data is not cached a second time"

# --- data integrity with direct_io
echo Y > /sys/module/tdisk/parameters/direct_io
dmesg -C
L1="$(make_loop dio_a 16)"
L2="$(make_loop dio_b 48)"
F3="$(make_file dio_c 16)"	# a file: direct I/O isn't used, must keep working
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$L1" && td_add_disk "$DEV" "$L2" && td_add_disk "$DEV" "$F3" || { fail "could not set up tDisk"; finish; exit 1; }
assert_eq "2" "$(dmesg | grep -c 'using direct I/O for /dev/loop')" "direct I/O is used for both block devices"
assert_eq "0" "$(dmesg | grep -c "using direct I/O for $F3")" "direct I/O is not used for the file"
SIZE="$(blockdev --getsize64 "$DEV")"

if command -v fio >/dev/null; then
	fio --name=dio --filename="$DEV" --rw=randrw --bs=4k --size=$((SIZE / 2)) --verify=crc32c --verify_backlog=256 \
		--ioengine=libaio --iodepth=16 --direct=1 --runtime=15 --time_based --verify_state_save=0 --output=/dev/null
	assert_eq "0" "$?" "fio random read/write with verify"
	fio --name=dio512 --filename="$DEV" --rw=randwrite --bs=4k --offset_align=512 --blockalign=512 --size=$((SIZE / 4)) \
		--verify=crc32c --do_verify=1 --ioengine=libaio --iodepth=8 --direct=1 --verify_state_save=0 --output=/dev/null
	assert_eq "0" "$?" "fio with 512 byte aligned offsets"
fi

mkfs.ext4 -q -F "$DEV" && MNT="$TD_TEST_DIR/dio-mnt" && mkdir -p "$MNT" && mount "$DEV" "$MNT"
assert_eq "0" "$?" "ext4 on the tDisk"
head -c 20M /dev/urandom > "$TD_TEST_DIR/dio-data"
on_cleanup "rm -f '$TD_TEST_DIR/dio-data'"
cp "$TD_TEST_DIR/dio-data" "$MNT/"
umount "$MNT"

# re-add: the data written with direct I/O must be on the devices
td_remove "$DEV"; sleep 0.5
echo N > /sys/module/tdisk/parameters/direct_io
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$L1" && td_add_disk "$DEV" "$L2" && td_add_disk "$DEV" "$F3" || fail "re-adding failed"
mount "$DEV" "$MNT"
assert_eq "$(sha256sum < "$TD_TEST_DIR/dio-data" | cut -d' ' -f1)" "$(sha256sum < "$MNT/dio-data" | cut -d' ' -f1)" "data written with direct I/O is readable with buffered I/O after re-adding"
umount "$MNT"
assert_true "fsck.ext4 reports a clean filesystem" fsck.ext4 -fn "$DEV"

td_remove "$DEV"
assert_no_kernel_problems "direct io"
finish
