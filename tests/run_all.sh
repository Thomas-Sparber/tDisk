#!/bin/bash
# Builds the module (unless NO_BUILD=1) and runs all tests:
#  - userspace unit tests (tests/unit)
#  - integration tests (tests/test_*.sh), these need root and load the module
# Usage: sudo tests/run_all.sh [test_name.sh ...]
cd "$(dirname "$0")" || exit 2
ROOT="$(cd .. && pwd)"

if [ -z "$NO_BUILD" ]; then
	make -C "$ROOT/kernel_module" > /tmp/tdisk-build.log 2>&1 || { cat /tmp/tdisk-build.log; echo "kernel module build failed" >&2; exit 2; }
fi

rc=0
tests=("$@")
if [ ${#tests[@]} -eq 0 ]; then
	echo "################ unit tests"
	make -s -C unit test || rc=1
	tests=(test_*.sh)
fi

for t in "${tests[@]}"; do
	echo "################ $t"
	if ! bash "./$t"; then rc=1; fi
done

if [ $rc -eq 0 ]; then echo "ALL TESTS PASSED"; else echo "SOME TESTS FAILED"; fi
exit $rc
