# SPDX-License-Identifier: GPL-2.0
# Sourced by the FS-UAE runners. Everything here waits for an event with a time limit, never for a fixed time.
# The caller keeps $pids, the processes to stop at the end.

# start_pty DIR: socat copies the emulator's serial port (the pty DIR/tty) to DIR/serial.log
start_pty() {
	[ ! -L "$1/tty" ] || unlink "$1/tty"
	: >"$1/serial.log"
	socat -u PTY,link="$1/tty",rawer CREATE:"$1/serial.log" &
	pids="$pids $!"
	_n=0
	until [ -e "$1/tty" ]; do
		if [ $_n -ge 100 ] || ! kill -0 $! 2>/dev/null; then
			echo "socat made no pty $1/tty" >&2
			return 1
		fi
		sleep 0.1
		_n=$((_n + 1))
	done
}

# start_xvfb DIR: an X server on a free display, so that runs at the same time do not type into each other; sets
# $XDISPLAY when it is ready. DISPLAY_NUM (":97") asks for a given display; it is an error when that one is in use.
start_xvfb() {
	: >"$1/display"
	Xvfb ${DISPLAY_NUM:+"$DISPLAY_NUM"} -displayfd 3 -screen 0 1024x768x24 -nolisten tcp 3>"$1/display" >/dev/null 2>&1 &
	pids="$pids $!"
	_n=0
	until [ "$(wc -l <"$1/display")" -gt 0 ]; do
		if [ $_n -ge 300 ] || ! kill -0 $! 2>/dev/null; then
			echo "Xvfb ${DISPLAY_NUM:-} did not start${DISPLAY_NUM:+ (display in use?)}" >&2
			return 1
		fi
		sleep 0.1
		_n=$((_n + 1))
	done
	read -r XDISPLAY <"$1/display"
	XDISPLAY=:$XDISPLAY
}

# take_shot SHOTS_DIR PID SECS COMMAND...: COMMAND presses the screenshot key of FS-UAE (process PID); sets $SHOT to the
# new cropped picture when it is complete. Fails after SECS or when FS-UAE is gone.
take_shot() {
	_dir=$1
	_pid=$2
	_end=$(($(date +%s) + $3))
	shift 3
	_old=$(ls -t "$_dir"/fs-uae-crop-*.png 2>/dev/null | head -n 1)
	"$@" || return 1
	while :; do
		SHOT=$(ls -t "$_dir"/fs-uae-crop-*.png 2>/dev/null | head -n 1)
		# IEND: the last chunk of a PNG file
		if [ -n "$SHOT" ] && [ "$SHOT" != "$_old" ] && tail -c 12 "$SHOT" | grep -aq IEND; then return 0; fi
		kill -0 "$_pid" 2>/dev/null && [ "$(date +%s)" -lt "$_end" ] || return 1
		sleep 0.2
	done
}
