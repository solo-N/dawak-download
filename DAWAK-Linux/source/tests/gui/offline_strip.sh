#!/bin/bash
# The strip that says the data is not being saved.
#
# A program that looks fine while nothing is being saved is the worst thing a
# shop could be handed, so this proves the three states in order: the strip is
# absent while the data process answers, it appears when the process is gone and
# cannot be started, and it goes again when the process comes back - by the
# Try again button, which asks the same question the timer asks.
#
#   offline_strip.sh <build dir> <work dir>
#
# Needs Xvfb, xdotool and scrot; without them it says so and passes, because a
# machine that cannot open a window cannot answer this question.
set -u

BUILD="${1:?build directory}"
WORK="${2:?work directory}"

for tool in Xvfb xdotool scrot; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "skipped: $tool is not installed"
    exit 0
  fi
done

DISPLAY_NUM="${DAWAK_TEST_DISPLAY:-:96}"
export DISPLAY="$DISPLAY_NUM"
DATA="$WORK/data"
BIN="$WORK/bin"
LOG="$DATA/dawak_gui.log"

rm -rf "$WORK"
mkdir -p "$BIN" "$DATA"
cp "$BUILD/dawak_gui" "$BUILD/dawak_data" "$BIN/"

Xvfb "$DISPLAY_NUM" -screen 0 1024x768x24 >"$WORK/xvfb.log" 2>&1 &
XVFB_PID=$!
cleanup() {
  kill "$GUI_PID" 2>/dev/null
  pkill -f "$BIN/dawak_data" 2>/dev/null
  kill "$XVFB_PID" 2>/dev/null
}
trap cleanup EXIT
sleep 1

"$BIN/dawak_gui" --data-dir "$DATA" --lang en >"$WORK/gui.log" 2>&1 &
GUI_PID=$!

wait_for() {   # wait_for <pattern> <seconds>
  local pattern="$1" seconds="$2" waited=0
  while [ "$waited" -lt "$seconds" ]; do
    if grep -q "$pattern" "$LOG" 2>/dev/null; then return 0; fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

if ! wait_for "service handshake: ok" 25; then
  echo "FAIL: the window never reached the data process" >&2
  exit 1
fi
if grep -q "the strip is shown" "$LOG"; then
  echo "FAIL: the strip was shown while the service was answering" >&2
  exit 1
fi
scrot -o "$WORK/strip-absent.png"

# The data process is taken away and cannot be started again, so the strip has
# nothing to hide it: this is the state a shop would be in if the file were
# missing or the process kept dying.
mv "$BIN/dawak_data" "$BIN/dawak_data.missing"
pkill -f "$BIN/dawak_data"
if ! wait_for "data service unreachable: the strip is shown" 25; then
  echo "FAIL: the strip never appeared after the data process was taken away" >&2
  exit 1
fi
scrot -o "$WORK/strip-shown.png"

# It comes back, and the button that asks again is what brings the program back.
mv "$BIN/dawak_data.missing" "$BIN/dawak_data"
xdotool mousemove 963 94 click 1
if ! wait_for "data service answered: the strip is hidden" 4; then
  echo "FAIL: Try again did not bring the data process back" >&2
  exit 1
fi
sleep 1
scrot -o "$WORK/strip-gone.png"
if grep -q "data service unreachable" <(tail -1 "$LOG"); then
  echo "FAIL: the strip was shown again after it cleared" >&2
  exit 1
fi
echo "the strip appears when the data process goes and clears when it returns"
