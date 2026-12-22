#!/bin/bash
# Access counter of the sectors (logarithmic counter, 7 bit):
#  - the count grows with the accesses
#  - clear_access_count resets the count but keeps the data
#  - when a sector reaches the maximum, all counts are halved
#    (auto_reset_access_count), otherwise the counts saturate
source "$(dirname "$0")/lib.sh"
command -v fio >/dev/null || { skip "fio not installed"; finish; exit 0; }

load_module
DEV="$(td_create 16384)"
D1="$(make_dev ac1 16)"
td_add_disk "$DEV" "$D1" || { fail "could not set up tDisk"; finish; exit 1; }
BS=16384
A=2	# logical sector which is hammered
B=7	# logical sector with a moderate access count

head -c $((BS * 10)) /dev/urandom > "$TD_TEST_DIR/ac-data"
on_cleanup "rm -f '$TD_TEST_DIR/ac-data'"
dd if="$TD_TEST_DIR/ac-data" of="$DEV" bs=$BS oflag=direct status=none
EXPECTED="$(sha256sum < "$TD_TEST_DIR/ac-data" | cut -d' ' -f1)"
read_sum() { dd if="$DEV" bs=$BS count=10 iflag=direct status=none | sha256sum | cut -d' ' -f1; }
count_of() { td_sector_field "$DEV" "$1" access_count; }

# reads_on <sector> <amount of 4k reads>
reads_on() {
	fio --name=hammer --filename="$DEV" --rw=read --bs=4k --offset=$(($1 * BS)) --size=$BS --io_size=$(($2 * 4096)) \
		--ioengine=libaio --iodepth=16 --direct=1 --output=/dev/null
}

# --- the count grows with the accesses
C0="$(count_of $B)"
reads_on $B 1000
C1="$(count_of $B)"
log "access count of sector $B: $C0 -> $C1 after 1000 reads"
[ "$C1" -gt 300 ] && [ "$C1" -lt 3000 ]
assert_eq "0" "$?" "1000 reads give an access count in the right order of magnitude ($C1)"

# --- clear_access_count resets the count and keeps the data
td clear_access_count "$DEV" >/dev/null
assert_eq "0" "$(count_of $B)" "access count is 0 after clear_access_count"
assert_eq "yes" "$(td_sector_field "$DEV" $B used)" "sector stays marked as used after clear_access_count"
assert_eq "$EXPECTED" "$(read_sum)" "data identical after clear_access_count"

# --- aging: hammer sector A until its counter reaches the maximum
td clear_access_count "$DEV" >/dev/null
reads_on $B 2000
BEFORE="$(count_of $B)"
# The logarithmic counter reaches its maximum after about 250000 accesses on
# average, but it is random. So it is read in steps until the other counts
# change (or 2 million reads were done).
log "hammering sector $A..."
for step in $(seq 1 10); do
	reads_on $A 200000
	AFTER="$(count_of $B)"
	[ "$AFTER" != "$BEFORE" ] && break
done
log "$((step * 200000)) reads on sector $A"
log "access count of sector $B: $BEFORE -> $AFTER, sector $A: $(count_of $A)"
assert_eq "1" "$(( $(count_of $A) > 60000 ))" "the hammered sector has a very high access count"
if td_has auto_reset_access_count; then
	assert_eq "1" "$(( AFTER * 4 < BEFORE * 3 ))" "the other access counts were halved when the maximum was reached ($BEFORE -> $AFTER)"
else
	assert_eq "$BEFORE" "$AFTER" "without auto reset the other access counts stay unchanged"
fi
assert_eq "$EXPECTED" "$(read_sum)" "data identical after the access counts were aged"

td_remove "$DEV"
assert_no_kernel_problems "access count"
finish
