#!/bin/bash
# Builds the kernel module in every feature variant (see variants.sh) and
# reports which variants compile. A variant with compiler warnings counts
# as failed. No root needed.
# Usage: tests/build_matrix.sh [variant ...]
cd "$(dirname "$0")" || exit 2
TD_ROOT_DIR="$(cd .. && pwd)"
source ./variants.sh

rc=0
for v in "${TD_VARIANTS[@]}"; do
	name="${v%%|*}"; flags="${v#*|}"
	if [ $# -gt 0 ] && ! printf '%s\n' "$@" | grep -qx "$name"; then continue; fi
	if build_variant "$name" "$flags"; then
		warnings="$(grep -c "warning:" "$TD_BUILD_ROOT/$name/build.log")"
		if [ "$warnings" -eq 0 ]; then
			printf '  ok:   %-26s %s\n' "$name" "$flags"
		else
			printf '  FAIL: %-26s %s (%d warnings)\n' "$name" "$flags" "$warnings"
			grep -E "warning:" "$TD_BUILD_ROOT/$name/build.log" | sed -E "s#^$TD_BUILD_ROOT/$name/##; s/^/        /" | head -15
			rc=1
		fi
	else
		printf '  FAIL: %-26s %s (build failed)\n' "$name" "$flags"
		grep -E "error:" "$TD_BUILD_ROOT/$name/build.log" | sed 's/^/        /' | head -15
		rc=1
	fi
done
exit $rc
