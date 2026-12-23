#!/bin/bash
# On-disk format 3 and the parity configuration (phase 2 of the parity feature):
#  - the header has a checksum and a generation, damaged headers are rejected,
#    headers of format 2 (no parity part) are still accepted
#  - the index of the disk with the highest generation is used (outdated disks are replaced)
#  - the parity configuration is stored in the header, the capacity reserves the parity
#  - the parity status can be read, the configuration only changes on an empty tDisk
source "$(dirname "$0")/lib.sh"
load_module

# par_field <tdisk> <field>: prints a field of parity_status
par_field() { td parity_status "$1" | awk -v f="$2" '$1 == f { print $3 }'; }

if ! td_has parity; then
	# Without parity support the configuration is refused and the status shows P = 0
	DEV="$(td_create 4096)"
	assert_false "set_parity is refused without parity support" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 1
	assert_eq "0" "$(par_field "$DEV" parity)" "status shows no parity"
	assert_eq "3" "$(par_field "$DEV" format)" "status shows the on-disk format"
	td_remove "$DEV"
	assert_no_kernel_problems "no parity"
	finish
	exit $?
fi
require files

# hdr <file> <field>: reads a field of the disk header (format 3), "valid" tells whether the checksum is correct
hdr() {
	python3 - "$1" "$2" <<'EOF'
import struct, sys, zlib
h = open(sys.argv[1], 'rb').read(128)
f = {
  'format': h[107], 'parity': h[108], 'width': h[109], 'state': h[110],
  'generation': struct.unpack_from('<I', h, 111)[0],
  'crc': struct.unpack_from('<I', h, 115)[0],
  'max_stripes': struct.unpack_from('<I', h, 119)[0],
  'table_crc': struct.unpack_from('<I', h, 123)[0],
  'group_shift': h[127],
  'disk_index': h[106],
  'blocksize': struct.unpack_from('<I', h, 86)[0],
  'size_blocks': struct.unpack_from('<Q', h, 90)[0],
  'max_sectors': struct.unpack_from('<Q', h, 98)[0],
}
z = h[:115] + b'\0\0\0\0' + h[119:]
f['valid'] = int((~zlib.crc32(z, 0xFFFFFFFF)) & 0xFFFFFFFF == f['crc'])
print(f[sys.argv[2]])
EOF
}
# usable <blocksize> <cache percent> <P> <width> <size in bytes of every device...>: expected capacity
# (with the headroom of the parity)
# (min of the size without parity and the parity limit) and the parity limit
usable() {
	python3 - "$@" <<'EOF'
import sys
bs, cache, par, width = [int(x) for x in sys.argv[1:5]]
sizes = [int(x) // bs for x in sys.argv[5:]]
cap = [s - s * cache // 100 for s in sizes]
def max_stripes(c, w):
    if w == 0 or len(c) < w: return 0
    lo, hi = 0, sum(c) // w
    while lo < hi:
        mid = lo + (hi - lo + 1) // 2
        if sum(min(x, mid) for x in c) >= w * mid: lo = mid
        else: hi = mid - 1
    return lo
# stripes of different widths (P+1..width): the best amount of stripes S
width = min(width, len(cap))
best = 0
if width > par:
    for s in range(0, max_stripes(cap, par + 1) + 1):
        best = max(best, min(sum(min(x, s) for x in cap), width * s) - par * s)
# minus the headroom (module parameter parity_headroom)
best -= best * int(open('/sys/module/tdisk/parameters/parity_headroom').read()) // 100
print(min(sum(cap), best) if par else sum(cap), best)
EOF
}
dev_sizes() { local i n; n="$(td get_internal_devices_count "$1" | tail -1)"; for i in $(seq 1 "$n"); do td_device_field "$1" "$i" size; done; }

########################################################## no parity: header, generation, checksum
D1="$(make_dev f1 12)"
D2="$(make_dev f2 20)"
DEV="$(td_create 16384)"
assert_eq "0" "$(par_field "$DEV" parity)" "new tDisk has no parity"
assert_eq "3" "$(par_field "$DEV" format)" "the on-disk format is 3"
td_add_disk "$DEV" "$D1" && td_add_disk "$DEV" "$D2" || { fail "could not set up tDisk"; finish; exit 1; }
assert_eq "0" "$(par_field "$DEV" parity)" "still no parity"
GEN="$(par_field "$DEV" generation)"
[ "$GEN" -ge 1 ]; assert_eq "0" "$?" "generation is counted when the tDisk is assembled ($GEN)"
assert_eq "ok,ok" "$(par_field "$DEV" states)" "both devices are ok"
assert_eq "0" "$(par_field "$DEV" degraded)" "not degraded"
SIZE="$(blockdev --getsize64 "$DEV")"
assert_eq "$((SIZE / 16384))" "$(par_field "$DEV" usable_blocks)" "without parity the whole tDisk is usable"
head -c $((SIZE - 1048576)) /dev/urandom > "$TD_TEST_DIR/fmt-data"
on_cleanup "rm -f '$TD_TEST_DIR/fmt-data'"
dd if="$TD_TEST_DIR/fmt-data" of="$DEV" bs=1M oflag=direct status=none
LEN=$((SIZE - 1048576))
EXPECTED="$(sha256sum < "$TD_TEST_DIR/fmt-data" | cut -d' ' -f1)"
read_sum() { dd if="$1" bs=4096 count=$((LEN / 4096)) iflag=direct status=none | sha256sum | cut -d' ' -f1; }
td_remove "$DEV"; sleep 0.5

assert_eq "3" "$(hdr "$D1" format)" "header of device 1 has format 3"
assert_eq "1" "$(hdr "$D1" valid)" "checksum of header 1 is valid"
assert_eq "1" "$(hdr "$D2" valid)" "checksum of header 2 is valid"
assert_eq "0" "$(hdr "$D1" parity)" "header: no parity"
assert_eq "$GEN" "$(hdr "$D1" generation)" "header 1 stores the generation"
assert_eq "$GEN" "$(hdr "$D2" generation)" "header 2 stores the generation"

assemble() { # <devices...>: new tDisk with the given devices in this order, prints the path
	local d dev
	dev="$(td_create "${BS:-16384}")" || return 1
	for d in "$@"; do td_add_disk "$dev" "$d" || { echo "adding $d failed" >&2; return 1; }; done
	echo "$dev"
}
DEV="$(assemble "$D1" "$D2")" || fail "re-assembling failed"
GEN2="$(par_field "$DEV" generation)"
[ "$GEN2" -gt "$GEN" ]; assert_eq "0" "$?" "generation grows with every assembly ($GEN -> $GEN2)"
assert_eq "$EXPECTED" "$(read_sum "$DEV")" "data is identical after re-assembling"
td_remove "$DEV"; sleep 0.5

########################################################## damaged and old headers
cp "$D1" "$TD_TEST_DIR/fmt-d1.bak"
on_cleanup "rm -f '$TD_TEST_DIR/fmt-d1.bak'"
# flip a bit in the blocksize field (offset 86) without fixing the checksum
python3 - "$D1" <<'EOF'
import sys
f = open(sys.argv[1], 'r+b'); f.seek(86); b = f.read(1); f.seek(86); f.write(bytes([b[0] ^ 1])); f.close()
EOF
assert_eq "0" "$(hdr "$D1" valid)" "the damaged header has a wrong checksum"
DEV="$(td_create 16384)"
assert_false "a device with a damaged header is rejected" td_add_disk "$DEV" "$D1"
assert_true "...with a message in dmesg" bash -c "dmesg | grep -q 'checksum of the device header is wrong'"
td_remove "$DEV"; sleep 0.5
cp "$TD_TEST_DIR/fmt-d1.bak" "$D1"

# Format 2 header: the parity part is zero and has no checksum
python3 - "$D1" <<'EOF'
import sys
f = open(sys.argv[1], 'r+b'); f.seek(107); f.write(b'\0' * 21); f.close()
EOF
assert_eq "0" "$(hdr "$D1" format)" "(prepared a format 2 header)"
DEV="$(assemble "$D1" "$D2")" || fail "a device with a format 2 header is accepted"
assert_eq "$EXPECTED" "$(read_sum "$DEV")" "data is readable with a format 2 header"
td_remove "$DEV"; sleep 0.5
assert_eq "3" "$(hdr "$D1" format)" "the header is written as format 3 afterwards"
assert_eq "1" "$(hdr "$D1" valid)" "...with a valid checksum"

# Unknown format
python3 - "$D1" <<'EOF'
import sys
f = open(sys.argv[1], 'r+b'); f.seek(107); f.write(bytes([7])); f.close()
EOF
DEV="$(td_create 16384)"
assert_false "an unknown on-disk format is rejected" td_add_disk "$DEV" "$D1"
td_remove "$DEV"; sleep 0.5
cp "$TD_TEST_DIR/fmt-d1.bak" "$D1"

########################################################## the highest generation wins
# Take the state of device 1, assemble twice more (the generation grows), then bring the old copy back
# and swap the index entries of two logical sectors in it
DEV="$(assemble "$D1" "$D2")"
cp "$D1" "$TD_TEST_DIR/fmt-old1"
on_cleanup "rm -f '$TD_TEST_DIR/fmt-old1'"
OLDGEN="$(hdr "$TD_TEST_DIR/fmt-old1" generation)"
td_remove "$DEV"; sleep 0.5
DEV="$(assemble "$D1" "$D2")"
# two logical sectors which are stored on device 1 (the placement depends on the measured performance)
read -r S1 S2 E1 E2 <<< "$(td get_all_sector_indices "$DEV" | awk '
	BEGIN { n = 0 }
	function flush() { if(l != "" && d == 1 && n < 2) { s[n] = l; e[n] = sc; n++ } }
	$1 == "logical_sector" { flush(); l = $3; d = 0; sc = "" }
	$1 == "disk" { d = $3 }
	$1 == "sector" { sc = $3 }
	END { flush(); if(n == 2) print s[0], s[1], e[0], e[1] }')"
if [ -z "$S1" ] || [ -z "$S2" ]; then fail "no two sectors on device 1 found"; finish; exit 1; fi
td_remove "$DEV"; sleep 0.5
NEWGEN="$(hdr "$D2" generation)"
[ "$NEWGEN" -gt "$OLDGEN" ]; assert_eq "0" "$?" "the current generation is newer than the old copy ($OLDGEN < $NEWGEN)"
python3 - "$TD_TEST_DIR/fmt-old1" "$S1" "$S2" <<'EOF'
import sys
p, a, b = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
f = open(p, 'r+b')
def get(n):
    f.seek(128 + 6 * n); return f.read(6)
ea, eb = get(a), get(b)
f.seek(128 + 6 * a); f.write(eb)
f.seek(128 + 6 * b); f.write(ea)
f.close()
EOF
# The header of the old copy is still valid (only the index was changed)
cp "$TD_TEST_DIR/fmt-old1" "$D1"
for order in "D2 D1" "D1 D2"; do
	dmesg -C
	set -- $order
	first="${!1}"; second="${!2}"
	DEV="$(assemble "$first" "$second")" || fail "assembling with the old copy ($order) failed"
	assert_eq "$E1" "$(td_sector_field "$DEV" "$S1" sector)" "outdated copy ($order): index entry of sector $S1 is the current one"
	assert_eq "$E2" "$(td_sector_field "$DEV" "$S2" sector)" "outdated copy ($order): index entry of sector $S2 is the current one"
	assert_eq "$EXPECTED" "$(read_sum "$DEV")" "outdated copy ($order): data is identical"
	if [ "$order" == "D2 D1" ]; then
		assert_true "outdated copy ($order): reported in dmesg" bash -c "dmesg | grep -q 'is outdated'"
	else
		assert_true "newer device ($order): reported in dmesg" bash -c "dmesg | grep -q 'is newer'"
	fi
	td_remove "$DEV"; sleep 0.5
	assert_eq "$(hdr "$D2" generation)" "$(hdr "$D1" generation)" "outdated copy ($order): both headers have the same generation again"
	# the copy has the old (bad) entries again for the next round
	cp "$TD_TEST_DIR/fmt-old1" "$D1"
done
cp "$TD_TEST_DIR/fmt-d1.bak" "$D1"
rm -f "$D1" "$D2"

########################################################## parity configuration
DEV="$(td_create 4096)"
assert_false "a parity of 3 is not implemented" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 3
assert_false "a parity of 7 is invalid" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 7
assert_false "a stripe width <= P is invalid" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 2 2
assert_false "a stripe width above the maximum is invalid" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 1 33
assert_eq "0" "$(par_field "$DEV" parity)" "invalid configurations change nothing"
assert_true "P=2 with width 6 can be set" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 2 6
assert_eq "2" "$(par_field "$DEV" parity)" "P=2"
assert_eq "6" "$(par_field "$DEV" width)" "width 6"
assert_true "the configuration can be changed while the tDisk is empty" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 1 4
assert_eq "1" "$(par_field "$DEV" parity)" "P=1"
assert_eq "4" "$(par_field "$DEV" width)" "width 4"
assert_eq "0" "$(par_field "$DEV" usable_blocks)" "an empty tDisk has no capacity"

P1="$(make_dev p1 8)"
P2="$(make_dev p2 16)"
P3="$(make_dev p3 32)"
td_add_disk "$DEV" "$P1" || fail "adding device 1 with parity failed"
assert_eq "0" "$(blockdev --getsize64 "$DEV")" "with one device nothing can be protected: no capacity"
assert_false "I/O is not possible without capacity" dd if=/dev/zero of="$DEV" bs=4096 count=1 oflag=direct status=none
td_add_disk "$DEV" "$P2" || fail "adding device 2 with parity failed"
td_add_disk "$DEV" "$P3" || fail "adding device 3 with parity failed"
assert_false "the parity can't be changed anymore with devices" "$TDISK_BIN" --temporary=yes set_parity "$DEV" 2 4
assert_eq "1" "$(par_field "$DEV" parity)" "the failed change did not happen"

SIZES="$(dev_sizes "$DEV" | tr '\n' ' ')"
read -r EXP_SIZE EXP_LIMIT <<< "$(usable 4096 10 1 4 $SIZES)"
assert_eq "$EXP_LIMIT" "$(par_field "$DEV" usable_blocks)" "usable blocks equal the capacity formula ($EXP_LIMIT)"
assert_eq "$((EXP_SIZE * 4096))" "$(blockdev --getsize64 "$DEV")" "the size of the tDisk is limited by the parity ($EXP_SIZE blocks)"
# the data must be protectable: parity blocks fit next to the data
[ "$EXP_SIZE" -lt "$(( (8 + 16 + 32) * 256 ))" ]; assert_eq "0" "$?" "the parity reserves space"
assert_eq "ok,ok,ok" "$(par_field "$DEV" states)" "all devices ok"
assert_eq "0" "$(par_field "$DEV" used_stripes)" "no stripes yet"
PENDING0="$(par_field "$DEV" pending_blocks)"
[ "$PENDING0" -le 32 ]; assert_eq "0" "$?" "no data yet (only a few blocks were touched by udev: $PENDING0)"
MAXSEC="$(td get_max_sectors "$DEV" | tail -1)"
EXPSTRIPES="$(python3 -c "print($MAXSEC // 4 + $MAXSEC // 16 + 16)")"
assert_eq "$EXPSTRIPES" "$(par_field "$DEV" max_stripes)" "size of the stripe table"

PSIZE="$(blockdev --getsize64 "$DEV")"
PLEN=$((PSIZE - 65536))
head -c "$PLEN" /dev/urandom > "$TD_TEST_DIR/fmt-pdata"
on_cleanup "rm -f '$TD_TEST_DIR/fmt-pdata'"
dd if="$TD_TEST_DIR/fmt-pdata" of="$DEV" bs=64k oflag=direct status=none
PEXPECTED="$(sha256sum < "$TD_TEST_DIR/fmt-pdata" | cut -d' ' -f1)"
pread_sum() { dd if="$1" bs=4096 count=$((PLEN / 4096)) iflag=direct status=none | sha256sum | cut -d' ' -f1; }
assert_eq "$PEXPECTED" "$(pread_sum "$DEV")" "data can be written and read with parity configured"
assert_false "removing a device of a tDisk with parity is not implemented yet" "$TDISK_BIN" --temporary=yes remove_disk "$DEV" 3
assert_eq "ok,ok,ok" "$(par_field "$DEV" states)" "...and nothing changed"
td_remove "$DEV"; sleep 0.5

for f in "$P1" "$P2" "$P3"; do
	assert_eq "1" "$(hdr "$f" valid)" "parity header of $(basename "$f") has a valid checksum"
	assert_eq "1" "$(hdr "$f" parity)" "parity header of $(basename "$f"): P=1"
	assert_eq "4" "$(hdr "$f" width)" "parity header of $(basename "$f"): width 4"
	assert_eq "$EXPSTRIPES" "$(hdr "$f" max_stripes)" "parity header of $(basename "$f"): size of the stripe table"
	assert_eq "0" "$(hdr "$f" group_shift)" "parity header of $(basename "$f"): bitmap group size 1"
done

# --- assemble again: configuration, capacity and data come from the disks
DEV="$(BS=4096 assemble "$P2" "$P3" "$P1")" || fail "re-assembling the parity disks failed"
assert_eq "1" "$(par_field "$DEV" parity)" "P=1 is restored from the header"
assert_eq "4" "$(par_field "$DEV" width)" "the width is restored from the header"
assert_eq "$PSIZE" "$(blockdev --getsize64 "$DEV")" "the size is restored"
assert_eq "$EXP_LIMIT" "$(par_field "$DEV" usable_blocks)" "the capacity is restored"
assert_eq "$PEXPECTED" "$(pread_sum "$DEV")" "data is identical after re-assembling (other order)"
USED_SECTORS="$(par_field "$DEV" pending_blocks)"
[ "$USED_SECTORS" -ge $((PLEN / 16384 * 4)) ] && [ "$USED_SECTORS" -le $((PSIZE / 4096)) ]
assert_eq "0" "$?" "all blocks with data are pending (not protected yet): $USED_SECTORS"
assert_eq "0" "$(par_field "$DEV" used_stripes)" "no stripes yet"
td_remove "$DEV"; sleep 0.5

# --- a device with a different parity configuration is rejected
OTHER="$(make_dev p4 16)"
DEV="$(td_create 4096)"
td_add_disk "$DEV" "$OTHER" || fail "adding a new device to a tDisk without parity failed"
assert_false "a device with parity doesn't fit into a tDisk without parity" td_add_disk "$DEV" "$P1"
assert_true "...with a message in dmesg" bash -c "dmesg | grep -q \"parity configuration of the device\""
td_remove "$DEV"; sleep 0.5
assert_no_kernel_problems "parity format"
finish
