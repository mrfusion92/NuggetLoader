#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Verdict on the serial log of an emulator run.
#
#   check-log.sh LOG FAIL_REGEX PASS_REGEX...
#
# Exit 0 only when LOG exists and is not empty, no line matches FAIL_REGEX and every PASS_REGEX (extended
# regular expressions) matches a line. FAIL_REGEX "kernel" is the list of fatal kernel messages; "" checks none.
# Otherwise it says why and exits 1. "check-log.sh --kernel-regex" prints that list.
KERNEL='Kernel panic|Oops|BUG: |BAD KERNEL TRAP|bad frame format|Unable to handle kernel'
if [ "${1:-}" = --kernel-regex ]; then echo "$KERNEL"; exit 0; fi
[ $# -ge 3 ] || { echo "usage: check-log.sh LOG FAIL_REGEX PASS_REGEX..." >&2; exit 2; }
log=$1
bad=$2
shift 2
[ "$bad" != kernel ] || bad=$KERNEL
if [ ! -s "$log" ]; then
	echo "FAIL: $log is missing or empty" >&2
	exit 1
fi
if [ -n "$bad" ] && grep -aqE -e "$bad" "$log"; then
	echo "FAIL: $log:" >&2
	grep -anE -m 5 -e "$bad" "$log" >&2
	exit 1
fi
for good in "$@"; do
	grep -aqE -e "$good" "$log" || { echo "FAIL: no \"$good\" in $log" >&2; exit 1; }
done
