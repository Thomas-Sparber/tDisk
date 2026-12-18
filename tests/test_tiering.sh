#!/bin/bash
# Multi-tier behaviour: a fast device (loop on tmpfs) and a slow device
# (dm-delay) are combined. Checks the initial optimization (first writes
# land on the fast tier), the migration of hot sectors and data integrity
# while sectors are being moved.
source "$(dirname "$0")/lib.sh"

SLOW_DELAY_MS="${SLOW_DELAY_MS:-4}"
FAST_MB=16
SLOW_MB=48

load_module
# The slow device is added FIRST on purpose: the driver has to sort by measured performance, not by index.
SLOW="$(make_slow_dev slow $SLOW_MB $SLOW_DELAY_MS)" || { fail "dm-delay not available"; finish; exit 1; }
FAST="$(make_loop fast $FAST_MB)"
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$SLOW" || fail "adding slow device failed"
td_add_disk "$DEV" "$FAST" || fail "adding fast device failed"
SIZE="$(blockdev --getsize64 "$DEV")"
BS=16384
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
SLOW_PERF="$(td_device_field "$DEV" "$SLOW_ID" avg_read_time_cycles)"
FAST_PERF="$(td_device_field "$DEV" "$FAST_ID" avg_read_time_cycles)"
log "measured read cycles: slow=$SLOW_PERF fast=$FAST_PERF"
assert_eq "1" "$(echo "$SLOW_PERF > $FAST_PERF" | bc)" "driver measured the slow device as slower"

# count logical sectors by the physical disk they currently live on
count_on_disk() { # <disk id> <first logical sector> <count>
	local s n=0
	for s in $(seq "$2" $(($2 + $3 - 1))); do
		[ "$(td_sector_field "$DEV" "$s" disk)" == "$1" ] && n=$((n + 1))
	done
	echo "$n"
}

# --- initial optimization: write less data than the fast tier can hold -> all of it should land on the fast tier
NSEC=100   # 1.6 MiB
head -c $((NSEC * BS)) /dev/urandom > "$TD_TEST_DIR/tier-data"
on_cleanup "rm -f '$TD_TEST_DIR/tier-data'"
dd if="$TD_TEST_DIR/tier-data" of="$DEV" bs=$BS oflag=direct status=none
assert_eq "$(sha256sum < "$TD_TEST_DIR/tier-data" | cut -d' ' -f1)" "$(dd if="$DEV" bs=$BS count=$NSEC iflag=direct status=none | sha256sum | cut -d' ' -f1)" "data readable after initial optimization"
ON_FAST="$(count_on_disk "$FAST_ID" 0 $NSEC)"
log "$ON_FAST of $NSEC freshly written sectors are on the fast device"
[ "$ON_FAST" -ge $((NSEC * 9 / 10)) ]
assert_eq "0" "$?" "at least 90% of newly written sectors landed on the fast tier"

# --- fill the whole tDisk so a part of the data has to live on the slow tier
head -c "$SIZE" /dev/urandom > "$TD_TEST_DIR/tier-full"
on_cleanup "rm -f '$TD_TEST_DIR/tier-full'"
dd if="$TD_TEST_DIR/tier-full" of="$DEV" bs=1M oflag=direct status=none
FULL_SUM="$(sha256sum < "$TD_TEST_DIR/tier-full" | cut -d' ' -f1)"
read_all() { dd if="$DEV" bs=1M status=none | sha256sum | cut -d' ' -f1; }
assert_eq "$FULL_SUM" "$(read_all)" "completely filled tDisk reads back identical"

# --- find some logical sectors which currently live on the slow tier
td clear_access_count "$DEV" >/dev/null
MAXSEC=$((SIZE / BS))
HOT=()
for s in $(seq $((MAXSEC - 1)) -1 0); do
	if [ "$(td_sector_field "$DEV" "$s" disk)" == "$SLOW_ID" ]; then HOT+=("$s"); fi
	[ "${#HOT[@]}" -ge 20 ] && break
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
PROMOTED=0
for s in "${HOT[@]}"; do [ "$(td_sector_field "$DEV" "$s" disk)" == "$FAST_ID" ] && PROMOTED=$((PROMOTED + 1)); done
log "$PROMOTED of ${#HOT[@]} hot sectors were promoted to the fast tier"
[ "$PROMOTED" -ge 15 ]
assert_eq "0" "$?" "at least 15 of 20 hot sectors were moved to the fast tier"
assert_eq "$FULL_SUM" "$(read_all)" "data identical after sectors were moved by the optimizer"

# --- sector moves must survive a remove/re-add (indices were written)
td_remove "$DEV"; sleep 0.5
DEV="$(td_create 16384)"
td_add_disk "$DEV" "$SLOW"; td_add_disk "$DEV" "$FAST"
assert_eq "$FULL_SUM" "$(read_all)" "data identical after re-adding the tiers"

td_remove "$DEV"
assert_no_kernel_problems "tiering"
finish
