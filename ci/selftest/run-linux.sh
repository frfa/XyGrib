#!/bin/bash
# Run XyGrib's self-test on Linux under Wayland (headless Weston) or X11
# (Xvfb), with a fresh home folder.
#   ci/selftest/run-linux.sh <XyGrib command> <output dir> wayland|x11 [extra options]
# e.g. -selftest-online as extra option to include the downloads.
# Needs weston (wayland) or Xvfb (x11). Exit code: the self-test's
# (0 all checks passed, 1 a check failed), or 3 when it wrote no report.
set -u
APP=$1; OUT=$2; MODE=$3; shift 3
HERE=$(cd "$(dirname "$0")" && pwd)
GRIB=$HERE/test.grib2
mkdir -p "$OUT"
export HOME=$(mktemp -d) APPIMAGE_EXTRACT_AND_RUN=1
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share XDG_CACHE_HOME=$HOME/.cache
export XDG_RUNTIME_DIR=$(mktemp -d) && chmod 700 "$XDG_RUNTIME_DIR"
unset WAYLAND_DISPLAY DISPLAY QT_QPA_PLATFORM
case "$MODE" in
  wayland)
    weston --backend=headless-backend.so --socket=wl-st --idle-time=0 > "$OUT/compositor.log" 2>&1 &
    SERVER=$!
    for i in $(seq 40); do [ -S "$XDG_RUNTIME_DIR/wl-st" ] && break; sleep 0.25; done
    export WAYLAND_DISPLAY=wl-st ;;
  x11)
    Xvfb :77 -screen 0 1600x1000x24 -nolisten tcp > "$OUT/compositor.log" 2>&1 &
    SERVER=$!
    for i in $(seq 40); do [ -e /tmp/.X11-unix/X77 ] && break; sleep 0.25; done
    # as on an X11 session: the AppImage's hook picks Wayland only with WAYLAND_DISPLAY
    export DISPLAY=:77 XDG_SESSION_TYPE=x11 ;;
  *) echo "mode: wayland or x11"; exit 2 ;;
esac
cd "$(mktemp -d)"
timeout 1000 $APP -Ini:appLanguage=en "-selftest:$OUT" "-selftest-grib:$GRIB" "$@" > "$OUT/selftest.log" 2>&1
rc=$?
kill $SERVER 2>/dev/null
grep "^selftest:" "$OUT/selftest.log" || tail -40 "$OUT/selftest.log"
[ -f "$OUT/report.json" ] || { echo "no report written (exit code $rc)"; exit 3; }
exit $rc
