#!/bin/bash
# Builds the kernel module in every feature variant (see variants.sh) and
# runs the integration tests against each of them.
# Usage: sudo tests/run_matrix.sh [variant ...]
# Logs: /tmp/tdisk-matrix/<variant>.log
cd "$(dirname "$0")" || exit 2
TD_ROOT_DIR="$(cd .. && pwd)"
source ./variants.sh
LOG_DIR="${LOG_DIR:-/tmp/tdisk-matrix}"
mkdir -p "$LOG_DIR"
rc=0

echo "################ unit tests"
make -s -C unit test || rc=1

summary=()
for v in "${TD_VARIANTS[@]}"; do
	name="${v%%|*}"; flags="${v#*|}"
	if [ $# -gt 0 ] && ! printf '%s\n' "$@" | grep -qx "$name"; then continue; fi

	echo "################ variant $name ($flags)"
	if ! build_variant "$name" "$flags"; then
		summary+=("FAIL  $name: build failed")
		rc=1
		continue
	fi

	TD_KO="$TD_BUILD_ROOT/$name/tdisk.ko" NO_BUILD=1 NO_UNIT=1 bash ./run_all.sh > "$LOG_DIR/$name.log" 2>&1
	result=$?
	grep -E "^== |FAIL" "$LOG_DIR/$name.log" | sed 's/^/  /'
	if [ $result -eq 0 ]; then
		summary+=("ok    $name")
	else
		summary+=("FAIL  $name (see $LOG_DIR/$name.log)")
		rc=1
	fi
done

echo "################ summary"
printf '%s\n' "${summary[@]}"
exit $rc
