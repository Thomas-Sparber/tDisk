#!/bin/bash
# Builds the module (unless NO_BUILD=1) and runs all tests:
#  - userspace unit tests (tests/unit, skipped with NO_UNIT=1)
#  - integration tests (tests/test_*.sh), these need root and load the module
# Usage: sudo tests/run_all.sh [test_name.sh ...]
# TD_KO=<path> tests another build of the module (see run_matrix.sh).
cd "$(dirname "$0")" || exit 2
ROOT="$(cd .. && pwd)"

if [ -z "$NO_BUILD" ]; then
	make -C "$ROOT/kernel_module" > /tmp/tdisk-build.log 2>&1 || { cat /tmp/tdisk-build.log; echo "kernel module build failed" >&2; exit 2; }
	make -C "$ROOT/backend/plugins/filedisk" > /dev/null 2>&1 || echo "warning: filedisk plugin could not be built" >&2
fi

rc=0
tests=("$@")
if [ ${#tests[@]} -eq 0 ]; then
	if [ -z "$NO_UNIT" ]; then
		echo "################ unit tests"
		make -s -C unit test || rc=1
	fi
	tests=(test_*.sh)
fi

for t in "${tests[@]}"; do
	echo "################ $t"
	if ! bash "./$t"; then rc=1; fi
done

if [ $rc -eq 0 ]; then echo "ALL TESTS PASSED"; else echo "SOME TESTS FAILED"; fi
exit $rc
