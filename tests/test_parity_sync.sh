#!/bin/bash
# Asynchronous parity (P=1): data is written first, the parity follows in the background.
#  - blocks with data become stripes, the parity of dirty stripes is calculated and verified on the disks
#    (tests/par_verify.py reads the stripe table and checks the XOR of every stripe)
#  - the state survives re-assembling, overwriting protected data makes the stripes dirty again
#  - new data in blocks which were taken by the parity (the sector gets another block)
#  - mixed device sizes, parity under load (parity_max_delay), moving sectors (optimizer)
#  - the optimizer moves sectors while the parity is calculated: the stripes stay valid
#  - a full tDisk is protected completely; without headroom writes may be refused (ENOSPC), but
#    everything which was accepted is protected
# The optimizer runs all the time (the test files have random performance differences).
source "$(dirname "$0")/lib.sh"
load_module
require files parity
BS=4096
FILL="$TD_ROOT/tests/par_fill.py"
VERIFY="$TD_ROOT/tests/par_verify.py"

# new_pdisk <width> <devices...>: creates a tDisk with P=1 and adds the devices
new_pdisk() {
	local width="$1" dev d
	shift
	dev="$(td_create $BS)" || return 1
	"$TDISK_BIN" --temporary=yes set_parity "$dev" 1 "$width" > /dev/null 2>&1 || return 1
	for d in "$@"; do td_add_disk "$dev" "$d" || { echo "adding $d failed" >&2; return 1; }; done
	echo "$dev"
}
# assemble_p <devices...>: like new_pdisk for disks which have a parity configuration already
assemble_p() {
	local dev d
	dev="$(td_create $BS)" || return 1
	for d in "$@"; do td_add_disk "$dev" "$d" || { echo "adding $d failed" >&2; return 1; }; done
	echo "$dev"
}
pfield() { td_par_field "$1" "$2"; }
# verify <files...>: runs par_verify, prints the result line
verify() { python3 "$VERIFY" "$@"; }
vfield() { echo "$1" | tr ' ' '\n' | awk -F= -v f="$2" '$1 == f { print $2 }'; }
rand_file() { head -c "$2" /dev/urandom > "$1"; on_cleanup "rm -f '$1'"; }
# put <file> <tdisk> <offset in bytes>
put() { dd if="$1" of="$2" bs=4096 seek=$(( $3 / 4096 )) oflag=direct conv=notrunc status=none; }
# content_ok <tdisk> <file> <offset>: the file is on the tDisk at this offset
content_ok() { [ "$(dd if="$2" bs=1M status=none | sha256sum | cut -d' ' -f1)" == "$(dd if="$1" bs=4096 skip=$(( $3 / 4096 )) count=$(( $(stat -c %s "$2") / 4096 )) iflag=direct status=none | sha256sum | cut -d' ' -f1)" ]; }

########################################################## basic: data -> stripes -> parity
A1="$(make_file a1 24)"; A2="$(make_file a2 24)"; A3="$(make_file a3 24)"
DEV="$(new_pdisk 4 "$A1" "$A2" "$A3")" || { fail "could not set up the tDisk"; finish; exit 1; }
SIZE="$(blockdev --getsize64 "$DEV")"
log "tDisk $DEV: $SIZE bytes"
HALF=$((SIZE / 2 / 4096 * 4096))
rand_file "$TD_TEST_DIR/ps-half" "$HALF"
put "$TD_TEST_DIR/ps-half" "$DEV" 0
assert_true "data is in the tDisk" content_ok "$DEV" "$TD_TEST_DIR/ps-half" 0
assert_true "the parity is calculated in the background" wait_parity_idle "$DEV" 90
assert_eq "0" "$(pfield "$DEV" dirty_groups)" "no dirty stripes after the work"
STRIPES="$(pfield "$DEV" used_stripes)"
COMPUTED="$(pfield "$DEV" stripes_computed)"
PENDING="$(pfield "$DEV" pending_blocks)"
log "stripes: $STRIPES, computed: $COMPUTED, pending blocks: $PENDING"
[ "$STRIPES" -gt 0 ]; assert_eq "0" "$?" "stripes were built"
[ "$COMPUTED" -ge "$STRIPES" ]; assert_eq "0" "$?" "the parity of every stripe was calculated"
assert_eq "0" "$PENDING" "all blocks with data are part of a stripe"
assert_true "data is identical after the parity work" content_ok "$DEV" "$TD_TEST_DIR/ps-half" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$A1" "$A2" "$A3")"; log "verify: $R"
assert_eq "$STRIPES" "$(vfield "$R" stripes)" "the stripe table on the disks has all stripes"
assert_eq "0" "$(vfield "$R" bad)" "the parity on the disks is correct for every stripe"
assert_eq "0" "$(vfield "$R" dirty)" "no dirty bits are left on the disks"
assert_eq "0" "$(vfield "$R" bad_chunks)" "the stripe table has no damaged chunk"
[ "$(vfield "$R" data_blocks)" -ge $((HALF / 4096)) ]; assert_eq "0" "$?" "every written block is protected ($(vfield "$R" data_blocks) blocks)"

########################################################## re-assemble, overwrite protected data
DEV="$(assemble_p "$A3" "$A1" "$A2")" || fail "re-assembling failed"
assert_eq "$STRIPES" "$(pfield "$DEV" used_stripes)" "the stripes are loaded from the disks"
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "nothing is pending after re-assembling"
assert_eq "0" "$(pfield "$DEV" dirty_groups)" "nothing is dirty after re-assembling"
assert_true "data is identical after re-assembling" content_ok "$DEV" "$TD_TEST_DIR/ps-half" 0
# overwrite a part in the middle: its stripes get dirty (and the dirty bits are written before the data)
QUARTER=$((HALF / 4 / 4096 * 4096))
rand_file "$TD_TEST_DIR/ps-over" "$QUARTER"
put "$TD_TEST_DIR/ps-over" "$DEV" $QUARTER
dd if="$TD_TEST_DIR/ps-half" of="$TD_TEST_DIR/ps-merged" bs=4096 status=none; on_cleanup "rm -f '$TD_TEST_DIR/ps-merged'"
dd if="$TD_TEST_DIR/ps-over" of="$TD_TEST_DIR/ps-merged" bs=4096 seek=$((QUARTER / 4096)) conv=notrunc status=none
assert_true "the parity is calculated again" wait_parity_idle "$DEV" 90
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "all blocks are in stripes after overwriting"
assert_true "overwritten data is readable" content_ok "$DEV" "$TD_TEST_DIR/ps-merged" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$A1" "$A2" "$A3")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "the parity is correct after overwriting"
assert_eq "0" "$(vfield "$R" dirty)" "no dirty bits after overwriting"

########################################################## fill the rest: blocks which the parity took are replaced
DEV="$(assemble_p "$A1" "$A2" "$A3")" || fail "re-assembling failed"
REST=$((SIZE - HALF))
rand_file "$TD_TEST_DIR/ps-rest" "$((REST / 4096 * 4096))"
put "$TD_TEST_DIR/ps-rest" "$DEV" $HALF
dd if="$TD_TEST_DIR/ps-rest" of="$TD_TEST_DIR/ps-merged" bs=4096 seek=$((HALF / 4096)) conv=notrunc status=none
assert_true "all data is readable after filling the tDisk" content_ok "$DEV" "$TD_TEST_DIR/ps-merged" 0
assert_true "full tDisk: the parity work ends" wait_parity_idle "$DEV" 120
log "full tDisk: stripes $(pfield "$DEV" used_stripes), pending blocks $(pfield "$DEV" pending_blocks)"
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "full tDisk: all data is protected"
assert_true "all data is readable after the parity work" content_ok "$DEV" "$TD_TEST_DIR/ps-merged" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$A1" "$A2" "$A3")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "the parity is correct with a full tDisk"
assert_eq "0" "$(vfield "$R" dirty)" "no dirty bits with a full tDisk"
assert_eq "$((SIZE / 4096))" "$(vfield "$R" data_blocks)" "full tDisk: every block is protected"
DEV="$(assemble_p "$A2" "$A3" "$A1")" || fail "re-assembling the full tDisk failed"
assert_true "a full tDisk is identical after re-assembling" content_ok "$DEV" "$TD_TEST_DIR/ps-merged" 0
td_remove "$DEV"; sleep 0.5
rm -f "$A1" "$A2" "$A3"

########################################################## devices of different sizes
M1="$(make_file m1 8)"; M2="$(make_file m2 16)"; M3="$(make_file m3 32)"; M4="$(make_file m4 64)"
DEV="$(new_pdisk 4 "$M1" "$M2" "$M3" "$M4")" || fail "could not set up the mixed tDisk"
MSIZE="$(blockdev --getsize64 "$DEV")"
MLEN=$((MSIZE * 6 / 10 / 4096 * 4096))
rand_file "$TD_TEST_DIR/ps-mixed" "$MLEN"
put "$TD_TEST_DIR/ps-mixed" "$DEV" 0
assert_true "mixed sizes: the parity work ends" wait_parity_idle "$DEV" 120
log "mixed sizes: size $MSIZE, stripes $(pfield "$DEV" used_stripes), pending blocks $(pfield "$DEV" pending_blocks)"
assert_true "mixed sizes: data is identical" content_ok "$DEV" "$TD_TEST_DIR/ps-mixed" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$M1" "$M2" "$M3" "$M4")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "mixed sizes: the parity is correct"
assert_eq "0" "$(vfield "$R" dirty)" "mixed sizes: no dirty bits"
[ "$(vfield "$R" stripes)" -gt 0 ]; assert_eq "0" "$?" "mixed sizes: stripes exist"
assert_eq "$((MLEN / 4096))" "$(vfield "$R" data_blocks)" "mixed sizes: every written block is protected"
rm -f "$M1" "$M2" "$M3" "$M4"

########################################################## the parity is also calculated under load (parity_max_delay)
L1="$(make_file l1 24)"; L2="$(make_file l2 24)"; L3="$(make_file l3 24)"
DEV="$(new_pdisk 3 "$L1" "$L2" "$L3")" || fail "could not set up the tDisk for the load test"
LSIZE="$(blockdev --getsize64 "$DEV")"
rand_file "$TD_TEST_DIR/ps-load" $((LSIZE / 3 / 4096 * 4096))
put "$TD_TEST_DIR/ps-load" "$DEV" 0
echo 600 > /sys/module/tdisk/parameters/parity_max_delay
on_cleanup "echo 30 > /sys/module/tdisk/parameters/parity_max_delay"
# fio keeps the tDisk busy (no idle time) in the upper third
fio --name=load --filename="$DEV" --rw=randwrite --bs=4k --direct=1 --ioengine=psync --runtime=14 --time_based \
	--offset=$((LSIZE * 2 / 3 / 4096 * 4096)) --size=$((LSIZE / 6 / 4096 * 4096)) --output="$TD_TEST_DIR/fio-load.log" > /dev/null 2>&1 &
FIO=$!
sleep 7
BEFORE="$(pfield "$DEV" stripes_computed)"
log "delay 600 s: after 7 s under load $BEFORE stripes are calculated"
echo 1 > /sys/module/tdisk/parameters/parity_max_delay
sleep 6
AFTER="$(pfield "$DEV" stripes_computed)"
log "delay 1 s: after 13 s under load $AFTER stripes are calculated"
[ "$AFTER" -gt "$BEFORE" ]; assert_eq "0" "$?" "with a short parity_max_delay the parity is calculated while the tDisk is busy"
wait "$FIO"
assert_true "the parity work ends after the load" wait_parity_idle "$DEV" 120
assert_true "data of the load test is identical" content_ok "$DEV" "$TD_TEST_DIR/ps-load" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$L1" "$L2" "$L3")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "load: the parity is correct"
assert_eq "0" "$(vfield "$R" dirty)" "load: no dirty bits"
rm -f "$L1" "$L2" "$L3"
echo 30 > /sys/module/tdisk/parameters/parity_max_delay

########################################################## the optimizer moves sectors while the parity is calculated
O1="$(make_slow_dev oslow 32 2)" || { fail "dm-delay not available"; finish; exit 1; }
O2="$(make_loop ofast1 16)"; O3="$(make_loop ofast2 16)"
DEV="$(new_pdisk 3 "$O1" "$O2" "$O3")" || fail "could not set up the tDisk for the optimizer test"
OSIZE="$(blockdev --getsize64 "$DEV")"
OLEN=$((OSIZE / 2 / 4096 * 4096))
rand_file "$TD_TEST_DIR/ps-opt" "$OLEN"
# new data goes to the cache of the fast devices first (initial optimization), also with parity
SLOW_ID=""
for i in 1 2 3; do [ "$(td_device_field "$DEV" "$i" path)" == "$O1" ] && SLOW_ID=$i; done
dd if="$TD_TEST_DIR/ps-opt" of="$DEV" bs=4096 count=100 oflag=direct status=none
ON_SLOW="$(td get_all_sector_indices "$DEV" | awk -v s="$SLOW_ID" '$1 == "logical_sector" { l = $3 } $1 == "disk" && l < 100 && $3 == s { n++ } END { print n + 0 }')"
log "cache first: $ON_SLOW of 100 new sectors are on the slow device"
[ "$ON_SLOW" -le 10 ]; assert_eq "0" "$?" "cache first: new data is written to the fast devices"
assert_true "cache first: the parity work ends" wait_parity_idle "$DEV" 60
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "cache first: the new data is protected"
put "$TD_TEST_DIR/ps-opt" "$DEV" 0
# make a part of the data hot, so the optimizer moves it to the fast devices
for i in 1 2 3 4 5 6; do dd if="$DEV" of=/dev/null bs=4096 count=$((OLEN / 4096 / 4)) skip=$((OLEN / 4096 / 2)) iflag=direct status=none; done
assert_true "optimizer: the parity work ends" wait_parity_idle "$DEV" 120
STRIPES_BEFORE="$(pfield "$DEV" used_stripes)"
COMPUTED_BEFORE="$(pfield "$DEV" stripes_computed)"
sleep 20
MOVED="$(td get_tdisk "$DEV" | awk '$1 == "bytes_optimized" { print $3 }')"
[ -n "$MOVED" ] || MOVED="$(for i in 1 2 3; do td_device_field "$DEV" $i bytes_written; done | paste -sd+ | bc)"
log "optimizer: $MOVED bytes, stripes $STRIPES_BEFORE -> $(pfield "$DEV" used_stripes), calculated $COMPUTED_BEFORE -> $(pfield "$DEV" stripes_computed)"
assert_eq "0" "$(pfield "$DEV" dirty_groups)" "optimizer: moving sectors makes no stripe dirty"
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "optimizer: moving sectors keeps the data protected"
assert_true "optimizer: data is identical while sectors are moved" content_ok "$DEV" "$TD_TEST_DIR/ps-opt" 0
td_remove "$DEV"; sleep 0.5
R="$(verify "$O1" "$O2" "$O3")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "optimizer: the parity is correct"
assert_eq "0" "$(vfield "$R" dirty)" "optimizer: no dirty bits"
assert_eq "$((OLEN / 4096))" "$(vfield "$R" data_blocks)" "optimizer: every written block is protected"

########################################################## admission: nothing is accepted which can't be protected
# A tDisk whose visible size is larger than the parity allows (the size in the headers is changed, so
# there is no parity reserve and no cache): writes of new data must fail with ENOSPC when the free
# sectors for the parity are used up, everything which was accepted must be protected.
N1="$(make_file n1 16)"; N2="$(make_file n2 16)"; N3="$(make_file n3 16)"
DEV="$(new_pdisk 3 "$N1" "$N2" "$N3")" || fail "could not set up the tDisk for the admission test"
NMAX="$(td get_max_sectors "$DEV" | tail -1)"
td_remove "$DEV"; sleep 0.5
# visible size = all sectors but 600 (some free sectors remain for the parity)
for f in "$N1" "$N2" "$N3"; do
	python3 - "$f" "$((NMAX - 600))" <<'EOF'
import struct, sys, zlib
f = open(sys.argv[1], 'r+b')
h = bytearray(f.read(128))
struct.pack_into('<Q', h, 90, int(sys.argv[2]))
struct.pack_into('<I', h, 115, 0)
struct.pack_into('<I', h, 115, (~zlib.crc32(bytes(h), 0xFFFFFFFF)) & 0xFFFFFFFF)
f.seek(0)
f.write(h)
f.close()
EOF
done
DEV="$(assemble_p "$N1" "$N2" "$N3")" || fail "re-assembling with the larger size failed"
W="$(python3 "$FILL" write "$DEV" 4096 adm "$TD_TEST_DIR/adm-refused")"
on_cleanup "rm -f '$TD_TEST_DIR/adm-refused'"
log "admission with a too large visible size: $W"
WRITTEN="$(echo "$W" | tr ' ' '\n' | awk -F= '$1 == "written" { print $2 }')"
assert_eq "0" "$(echo "$W" | tr ' ' '\n' | awk -F= '$1 == "errors" { print $2 }')" "admission: writes fail only with ENOSPC"
[ "$(echo "$W" | tr ' ' '\n' | awk -F= '$1 == "refused" { print $2 }')" -gt 0 ]; assert_eq "0" "$?" "admission: writes which can't be protected are refused"
assert_true "admission: reported in dmesg" bash -c "dmesg | grep -q 'No space for the parity of new data'"
assert_true "admission: the parity work ends" wait_parity_idle "$DEV" 120
assert_eq "0" "$(pfield "$DEV" pending_blocks)" "admission: everything which was accepted is protected"
assert_eq "ok=$WRITTEN bad=0" "$(python3 "$FILL" verify "$DEV" 4096 adm "$TD_TEST_DIR/adm-refused")" "admission: the accepted data is readable"
td_remove "$DEV"; sleep 0.5
R="$(verify "$N1" "$N2" "$N3")"; log "verify: $R"
assert_eq "0" "$(vfield "$R" bad)" "admission: the parity is correct"
assert_eq "$WRITTEN" "$(vfield "$R" data_blocks)" "admission: every accepted block is protected"
rm -f "$N1" "$N2" "$N3"

assert_no_kernel_problems "parity sync"
finish
