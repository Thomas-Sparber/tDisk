#!/bin/bash
# Multi-tier behaviour: a fast device (loop on tmpfs) and a slow device
# (dm-delay) are combined. Checks the performance measurement, the initial
# optimization (first writes land on the fast tier), the migration of hot
# sectors and data integrity while sectors are being moved. The checks
# depend on the features of the module.
source "$(dirname "$0")/lib.sh"

SLOW_DELAY_MS="${SLOW_DELAY_MS:-4}"
FAST_MB=16
SLOW_MB=48
BS=16384

load_module
require files

# With measure_performance every request is timed. Through the page cache of
# the internal devices the slow device would look as fast as the fast one as
# soon as the data is cached, so the devices are accessed with direct I/O.
if td_has measure_performance; then
	echo Y > /sys/module/tdisk/parameters/direct_io
	on_cleanup "echo N > /sys/module/tdisk/parameters/direct_io"
	log "measure_performance: using direct I/O for the devices"
fi

# The slow device is added FIRST on purpose: the driver has to sort by measured performance, not by index.
SLOW="$(make_slow_dev slow $SLOW_MB $SLOW_DELAY_MS)" || { fail "dm-delay not available"; finish; exit 1; }
FAST="$(make_loop fast $FAST_MB)"
DEV="$(td_create $BS)"
td_add_disk "$DEV" "$SLOW" || fail "adding slow device failed"
td_add_disk "$DEV" "$FAST" || fail "adding fast device failed"
SIZE="$(blockdev --getsize64 "$DEV")"
MAXSEC=$((SIZE / BS))
log "tDisk $DEV: $SIZE bytes, slow=$SLOW, fast=$FAST"

dev_id_of() { # <path>
	local i n
	n="$(td get_internal_devices_count "$DEV" | tail -1)"
	for i in $(seq 1 "$n"); do
		[ "$(td_device_field "$DEV" "$i" path)" == "$1" ] && { echo "$i"; return; }
	done
}
SLOW_ID="$(dev_id_of "$SLOW")"
FAST_ID="$(dev_id_of "$FAST")"
assert_ne "" "$SLOW_ID" "slow device is registered"
assert_ne "" "$FAST_ID" "fast device is registered"

check_performance() {
	local slow fast
	slow="$(td_device_field "$DEV" "$SLOW_ID" avg_read_time_cycles)"
	fast="$(td_device_field "$DEV" "$FAST_ID" avg_read_time_cycles)"
	log "measured read performance (ns per 4 KiB): slow=$slow fast=$fast"
	assert_eq "1" "$(echo "$slow > $fast" | bc)" "driver measured the slow device as slower ($1)"
}

# The performance is known right away with the ping measurement,
# otherwise only after the first requests (measure_performance)
PERF_KNOWN=false
if td_has measure_ping_performance; then
	check_performance "when the devices were added"
	PERF_KNOWN=true
fi

# disk_of_sectors <first> <count>: prints the disk of each logical sector
disk_of_sectors() {
	td get_all_sector_indices "$DEV" | awk -v first="$1" -v count="$2" '
		$1 == "logical_sector" { l = $3 }
		$1 == "disk" && l >= first && l < first + count { print $3 }'
}

# --- initial optimization: write less data than the fast tier can hold -> all of it should land on the fast tier
NSEC=100   # 1.6 MiB
head -c $((NSEC * BS)) /dev/urandom > "$TD_TEST_DIR/tier-data"
on_cleanup "rm -f '$TD_TEST_DIR/tier-data'"
dd if="$TD_TEST_DIR/tier-data" of="$DEV" bs=$BS oflag=direct status=none
assert_eq "$(sha256sum < "$TD_TEST_DIR/tier-data" | cut -d' ' -f1)" "$(dd if="$DEV" bs=$BS count=$NSEC iflag=direct status=none | sha256sum | cut -d' ' -f1)" "data readable after the first write"
ON_FAST="$(disk_of_sectors 0 $NSEC | grep -cx "$FAST_ID")"
log "$ON_FAST of $NSEC freshly written sectors are on the fast device"
if td_has initial_optimization && $PERF_KNOWN; then
	assert_eq "1" "$(( ON_FAST >= NSEC * 9 / 10 ))" "at least 90% of newly written sectors landed on the fast tier"
else
	skip "initial optimization check (needs initial_optimization and measure_ping_performance)"
fi

# --- fill the whole tDisk so a part of the data has to live on the slow tier
head -c "$SIZE" /dev/urandom > "$TD_TEST_DIR/tier-full"
on_cleanup "rm -f '$TD_TEST_DIR/tier-full'"
dd if="$TD_TEST_DIR/tier-full" of="$DEV" bs=1M oflag=direct status=none
FULL_SUM="$(sha256sum < "$TD_TEST_DIR/tier-full" | cut -d' ' -f1)"
read_all() { dd if="$DEV" bs=1M iflag=direct status=none | sha256sum | cut -d' ' -f1; }
assert_eq "$FULL_SUM" "$(read_all)" "completely filled tDisk reads back identical"

if ! $PERF_KNOWN && td_has measure_performance; then
	check_performance "after the first requests"
	PERF_KNOWN=true
fi

# --- find some logical sectors which currently live on the slow tier
td clear_access_count "$DEV" >/dev/null
HOT=()
mapfile -t ALL_DISKS < <(disk_of_sectors 0 "$MAXSEC")
for ((s = MAXSEC - 1; s >= 0 && ${#HOT[@]} < 20; s--)); do
	[ "${ALL_DISKS[$s]}" == "$SLOW_ID" ] && HOT+=("$s")
done
log "hot candidates (on slow disk): ${HOT[*]}"
assert_eq "20" "${#HOT[@]}" "found 20 sectors living on the slow tier"

# --- hammer them with reads, then leave the device idle so the optimizer can promote them
end=$((SECONDS + 10))
while [ $SECONDS -lt $end ]; do
	for s in "${HOT[@]}"; do dd if="$DEV" of=/dev/null bs=$BS skip="$s" count=1 iflag=direct status=none; done
done
log "waiting for the optimizer..."
sleep 30
mapfile -t ALL_DISKS < <(disk_of_sectors 0 "$MAXSEC")
PROMOTED=0
for s in "${HOT[@]}"; do [ "${ALL_DISKS[$s]}" == "$FAST_ID" ] && PROMOTED=$((PROMOTED + 1)); done
log "$PROMOTED of ${#HOT[@]} hot sectors were promoted to the fast tier"
if td_has move_sectors && $PERF_KNOWN; then
	assert_eq "1" "$(( PROMOTED >= 15 ))" "at least 15 of 20 hot sectors were moved to the fast tier"
else
	assert_eq "0" "$PROMOTED" "no sectors are moved without move_sectors / performance measurement"
fi
assert_eq "$FULL_SUM" "$(read_all)" "data identical after the optimizer ran"

# --- sector moves must survive a remove/re-add (indices were written)
td_remove "$DEV"; sleep 0.5
DEV="$(td_create $BS)"
td_add_disk "$DEV" "$SLOW"; td_add_disk "$DEV" "$FAST"
assert_eq "$FULL_SUM" "$(read_all)" "data identical after re-adding the tiers"

td_remove "$DEV"
assert_no_kernel_problems "tiering"
finish
