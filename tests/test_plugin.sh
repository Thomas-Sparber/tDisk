#!/bin/bash
# Netlink plugin interface: the blackhole plugin (userspace) is used as an
# internal device. Writes to it are discarded and reads return zeros, so
# only the communication path is checked, together with a real file device.
source "$(dirname "$0")/lib.sh"

BH_DIR="$TD_ROOT/backend/plugins/blackhole"
[ -x "$BH_DIR/blackhole" ] || { log "blackhole plugin not built, skipping"; finish; exit 0; }

load_module
(cd "$BH_DIR" && exec ./blackhole $((64 * 1024 * 1024)) > "$TD_TEST_DIR/blackhole.log" 2>&1) &
BH_PID=$!
on_cleanup "kill $BH_PID"
sleep 1
assert_true "plugin process is running" kill -0 "$BH_PID"

DEV="$(td_create 16384)"
F="$(make_file pl 10)"
assert_true "adding a file device succeeds" td_add_disk "$DEV" "$F"
SIZE1="$(blockdev --getsize64 "$DEV")"
assert_true "adding the blackhole plugin succeeds" td_add_disk "$DEV" blackhole
SIZE2="$(blockdev --getsize64 "$DEV")"
[ "$SIZE2" -gt $((SIZE1 + 50 * 1024 * 1024)) ]
assert_eq "0" "$?" "capacity grew by ~64 MiB through the plugin ($SIZE1 -> $SIZE2)"

assert_true "writing across file and plugin device succeeds" \
	timeout 60 dd if=/dev/urandom of="$DEV" bs=1M count=$((SIZE2 / 1048576)) oflag=direct status=none
assert_true "reading the whole tDisk succeeds" \
	timeout 60 dd if="$DEV" of=/dev/null bs=1M iflag=direct status=none

# a vanished plugin must lead to a clean error, not to a hang or oops
kill "$BH_PID"; wait "$BH_PID" 2>/dev/null
td_remove "$DEV"
sleep 0.5
DEV="$(td_create 16384)"
assert_false "adding the plugin fails while it is not running" td_add_disk "$DEV" blackhole
td_remove "$DEV"

assert_no_kernel_problems "plugin"
finish
