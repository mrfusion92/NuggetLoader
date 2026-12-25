#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Run QEMU headless for at most SECONDS, serial port into LOG:
#   run-qemu.sh LOG SECONDS QEMU ARGS...
#   run-qemu.sh --stdin LOG SECONDS QEMU ARGS...      this program's stdin is the serial input
# The old LOG is removed first: a QEMU that does not start must not pass with the log of an earlier run.
# Exit 0 when QEMU ran until the time limit or ended by itself with 0. The verdict is test/check-log.sh LOG.
stdin=0
if [ "$1" = --stdin ]; then stdin=1; shift; fi
log=$1
limit=$2
shift 2
rm -f "$log" || exit 1
if [ $stdin = 1 ]; then
	timeout "$limit" "$@" -monitor none -display none -serial stdio >"$log"
else
	timeout "$limit" "$@" -monitor none -display none -serial "file:$log" </dev/null
fi
rc=$?
case $rc in
0 | 124) exit 0 ;;
*) echo "FAIL: $1 ended with exit code $rc" >&2; exit 1 ;;
esac
