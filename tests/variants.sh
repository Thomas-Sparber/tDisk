#!/bin/bash
# Feature variants of the kernel module (see kernel_module/include/tdisk/config.h).
# Format: <name> <TD_CONFIG flags...>
# Used by build_matrix.sh and run_matrix.sh.
TD_VARIANTS=(
	"default|"
	"netlink|-DTD_NETLINK"
	"netlink-no-plugins|-DTD_NETLINK -DTD_NO_PLUGINS"
	"no-files|-DTD_NO_FILES -DTD_NETLINK"
	"no-move-sectors|-DTD_NO_MOVE_SECTORS"
	"no-auto-reset|-DTD_NO_AUTO_RESET_ACCESS_COUNT"
	"measure-performance|-DTD_MEASURE_PERFORMANCE"
	"no-ping-performance|-DTD_NO_MEASURE_PING_PERFORMANCE"
	"only-request-performance|-DTD_NO_MEASURE_PING_PERFORMANCE -DTD_MEASURE_PERFORMANCE"
	"no-initial-optimization|-DTD_NO_INITIAL_OPTIMIZATION"
	"async|-DTD_ASYNC_OPERATIONS"
	"no-parity|-DTD_NO_PARITY"
	"all-on|-DTD_NETLINK -DTD_MEASURE_PERFORMANCE -DTD_ASYNC_OPERATIONS"
	"minimal|-DTD_NO_MOVE_SECTORS -DTD_NO_AUTO_RESET_ACCESS_COUNT -DTD_NO_MEASURE_PING_PERFORMANCE -DTD_NO_INITIAL_OPTIMIZATION"
)

TD_BUILD_ROOT="${TD_BUILD_ROOT:-/tmp/tdisk-variants-$(id -u)}"

# build_variant <name> <flags>: builds the module into $TD_BUILD_ROOT/<name>/tdisk.ko
build_variant() {
	local name="$1" flags="$2" dir="$TD_BUILD_ROOT/$1"
	rm -rf "$dir"
	mkdir -p "$dir"
	cp -r "$TD_ROOT_DIR/kernel_module/src" "$TD_ROOT_DIR/kernel_module/include" "$TD_ROOT_DIR/kernel_module/Makefile" "$dir/"
	rm -f "$dir"/src/*.o "$dir"/src/.*.cmd
	make -C "$dir" TD_CONFIG="$flags" > "$dir/build.log" 2>&1
}
