#!/system/bin/sh
# hwc_probe.sh — real-panel-output probe for ebba mainline-6.12 (run as root).
#
# Layout on the phone:  /mnt/vendor/persist/hwc/{mirror,hwc_probe.sh,probe.out}
# Call from the persist helper (after the gfx v2 recipe so SF is already up):
#     HWC=/mnt/vendor/persist/hwc
#     [ -x $HWC/hwc_probe.sh ] && sh $HWC/hwc_probe.sh
# or manually as root:   HWC_STAGE=/mnt/vendor/persist/hwc sh /mnt/vendor/persist/hwc/hwc_probe.sh
#
# Phases (WATCH THE PANEL: 1080x2400 AMOLED, card1-DSI-1):
#   PANEL TEST 1 : 8 s color bars through /dev/graphics/fb0 (fbdev emulation)
#   PANEL TEST 2 : 8 s color bars through /dev/dri/card1 dumb buffer + SETCRTC + DIRTYFB
#   STAGE shot   : one `screencap` with a timeout; if it hangs, dump SF / screencap stacks
#   PANEL TEST 3 : show that shot.raw on the panel (static frame) if screencap worked
#   PANEL TEST 4 : live `screencap` -> DRM mirror for LIVE_SECS if screencap worked
#
# Everything is appended to $HWC_STAGE/probe.out and mirrored to logcat tag "HWC".
# Total ~40-70 s.  Tunables: BARS_SECS, SHOT_TIMEOUT, LIVE_SECS, HWC_STAGE, MIRROR.

H=${HWC_STAGE:-/mnt/vendor/persist/hwc}
MIRROR=${MIRROR:-$H/mirror}
OUT=$H/probe.out
BARS_SECS=${BARS_SECS:-8}
SHOT_TIMEOUT=${SHOT_TIMEOUT:-12}
LIVE_SECS=${LIVE_SECS:-15}
SHOT=$H/shot.raw

mkdir -p "$H"
exec >>"$OUT" 2>&1

say() { echo "[$(date +%H:%M:%S 2>/dev/null)] $*"; log -t HWC "$*" 2>/dev/null || true; }
have() { command -v "$1" >/dev/null 2>&1; }

say "===== HWC PROBE start $(date 2>/dev/null) ====="
say "stage=$H mirror=$MIRROR"

# ---------------------------------------------------------------- snapshot
say "STAGE 0 snapshot"
echo "-- props"
getprop | grep -E 'sys\.boot_completed|init\.svc\.(surfaceflinger|vendor\.qti\.hardware\.display\.composer|vendor\.qti\.hardware\.display\.allocator)|persist\.graphics\.egl|vendor\.display\.enable_null_display|ro\.hardware\.(egl|vulkan|gralloc)|debug\.sf\.hwc_service_name|ro\.debuggable'
echo "-- /dev/dri /dev/fb /dev/graphics"
ls -l /dev/dri 2>&1
ls -l /dev/fb* /dev/graphics/fb* /dev/graphics 2>&1
echo "-- /sys/class/graphics + /proc/fb"
for f in /sys/class/graphics/fb*; do [ -e "$f" ] && echo "$f name=$(cat $f/name 2>/dev/null)"; done
cat /proc/fb 2>&1
echo "-- backlight"
for b in /sys/class/backlight/*; do [ -e "$b/brightness" ] && echo "$b brightness=$(cat $b/brightness 2>/dev/null)/$(cat $b/max_brightness 2>/dev/null)"; done
echo "-- services"
service list 2>/dev/null | grep -iE 'SurfaceFlinger|composer|allocator|graphics.allocator' | head -8
echo "-- ps"
ps -A 2>/dev/null | grep -E 'surfaceflinger|composer-service|display\.allocator' | grep -v grep | head -8
echo "-- SF --display-id"
dumpsys SurfaceFlinger --display-id 2>&1 | head -8
echo "-- SF key lines"
dumpsys SurfaceFlinger 2>/dev/null | grep -E '^(Display|  HWC display|EGL implementation|GLES|Vulkan|RE |Active Layers|    refresh-rate|  PowerMode|DisplayDevice)' | head -24
echo "-- dmesg (tail, drm/msm/dsi/fb) "
dmesg 2>/dev/null | grep -iE 'drm:|msm_dpu|dsi|fb0|msmdrmfb|panel-oplus|dpu_' | tail -25
echo "--"

# ---------------------------------------------------------------- mirror selftest/info
say "STAGE 1 mirror selftest"
[ -x "$MIRROR" ] && "$MIRROR" selftest || say "mirror missing at $MIRROR"
say "STAGE 2 mirror info"
[ -x "$MIRROR" ] && timeout 20 "$MIRROR" info || say "mirror info failed"

# ---------------------------------------------------------------- fbdev bars
say "PANEL TEST 1 (fbdev bars) START ${BARS_SECS}s — look at the panel"
[ -x "$MIRROR" ] && timeout $((BARS_SECS + 15)) "$MIRROR" bars --fbdev --secs "$BARS_SECS" --fps 5
say "PANEL TEST 1 END rc=$?"
sleep 1

# ---------------------------------------------------------------- DRM dumb-buffer bars
say "PANEL TEST 2 (DRM card1 bars) START ${BARS_SECS}s — look at the panel"
[ -x "$MIRROR" ] && timeout $((BARS_SECS + 15)) "$MIRROR" bars --secs "$BARS_SECS" --fps 5
say "PANEL TEST 2 END rc=$?"
sleep 1

# ---------------------------------------------------------------- screencap probe
SHOT_OK=0
if [ -x /system/bin/screencap ] && pidof surfaceflinger >/dev/null 2>&1; then
  say "STAGE 3 screencap (timeout ${SHOT_TIMEOUT}s) -> $SHOT"
  rm -f "$SHOT" "$H/screencap.stderr" "$H/screencap_bt.txt" "$H/sf_bt.txt"
  /system/bin/screencap > "$SHOT" 2> "$H/screencap.stderr" &
  SCPID=$!
  sleep "$SHOT_TIMEOUT"
  if kill -0 "$SCPID" 2>/dev/null; then
    SF=$(pidof surfaceflinger | awk '{print $1}')
    say "screencap STILL RUNNING after ${SHOT_TIMEOUT}s: pid=$SCPID sf=$SF $(wc -c < "$SHOT" 2>/dev/null) bytes so far"
    echo "-- screencap wchan/comm"
    cat /proc/$SCPID/wchan 2>/dev/null; echo
    cat /proc/$SCPID/comm 2>/dev/null
    echo "-- screencap threads (tid comm wchan)"
    for t in /proc/$SCPID/task/*; do echo "$(basename $t) $(cat $t/comm 2>/dev/null) $(cat $t/wchan 2>/dev/null)"; done 2>/dev/null | head -20
    echo "-- SF threads (tid comm wchan)"
    for t in /proc/$SF/task/*; do echo "$(basename $t) $(cat $t/comm 2>/dev/null) $(cat $t/wchan 2>/dev/null)"; done 2>/dev/null | head -80
    echo "-- SF main kernel stack"
    cat /proc/$SF/stack 2>/dev/null | head -20
    echo "-- debuggerd -b screencap -> screencap_bt.txt"
    timeout 30 debuggerd -b "$SCPID" > "$H/screencap_bt.txt" 2>&1
    echo "-- debuggerd -b surfaceflinger -> sf_bt.txt"
    timeout 30 debuggerd -b "$SF" > "$H/sf_bt.txt" 2>&1
    grep -nE 'Cmdline|#0[0-9]|surfaceflinger|libsurfaceflinger|libEGL|libGLES|libgui|libbinder|capture|Capture|screenshot|RenderEngine|egl|vulkan|fence|Fence' "$H/screencap_bt.txt" 2>/dev/null | head -30
    echo "-- SF bt interesting frames"
    grep -nE '^  |^#|RenderEngine|EGL|vulkan|Vulkan|fence|Fence|surfaceflinger|libgui|libbinder|Composer|HWC|hwc' "$H/sf_bt.txt" 2>/dev/null | head -120
    echo "-- logcat tail (SF/screenshot/capture/hwc)"
    logcat -d -b main -t 2500 2>/dev/null | grep -iE 'SurfaceFlinger|screenshot|capture|ScreenCapture|RenderEngine| hwc |HWC2' | tail -60
    echo "-- crash buffer tail"
    logcat -d -b crash -t 200 2>/dev/null | grep -iE 'surfaceflinger|screencap|Abort|signal' | tail -20
    kill -9 "$SCPID" 2>/dev/null
    wait "$SCPID" 2>/dev/null
    sleep 1
    say "screencap killed (hung)"
  else
    wait "$SCPID"
    RC=$?
    SZ=$(wc -c < "$SHOT" 2>/dev/null)
    say "screencap exited rc=$RC size=${SZ:-0}"
    echo "-- screencap stderr"
    cat "$H/screencap.stderr" 2>/dev/null | head -20
    if [ "${SZ:-0}" -gt 16 ]; then SHOT_OK=1; fi
  fi
  if [ "$SHOT_OK" = 1 ]; then
    echo "-- screencap raw header (w h fmt colorspace, LE u32)"
    od -An -tu4 -N16 "$SHOT" 2>/dev/null
    say "PANEL TEST 3 (static screenshot on panel, ~4s) START"
    [ -x "$MIRROR" ] && timeout 25 "$MIRROR" feed --source file --file "$SHOT" --fps 1
    say "PANEL TEST 3 END rc=$?"
    say "PANEL TEST 4 (live screencap -> DRM mirror) START ${LIVE_SECS}s"
    [ -x "$MIRROR" ] && timeout $((LIVE_SECS + 30)) "$MIRROR" feed --source screencap --secs "$LIVE_SECS" --fps 1 --timeout-ms 5000
    say "PANEL TEST 4 END rc=$?"
  else
    say "no usable shot.raw -> skipping PANEL TEST 3/4"
  fi
else
  say "STAGE 3 skipped: no /system/bin/screencap or surfaceflinger not running"
fi

# ---------------------------------------------------------------- final snapshot
say "STAGE 5 final snapshot"
echo "-- ps"
ps -A 2>/dev/null | grep -E 'surfaceflinger|composer-service' | grep -v grep | head -5
echo "-- props"
getprop sys.boot_completed; getprop init.svc.surfaceflinger; getprop init.svc.vendor.qti.hardware.display.composer
echo "-- files in $H"
ls -l "$H" 2>&1
echo "-- crash tail"
logcat -d -b crash -t 120 2>/dev/null | grep -E 'Fatal signal|Abort message|Cmdline:' | tail -12
echo "-- dmesg tail (gfx)"
dmesg 2>/dev/null | tail -15
say "===== HWC PROBE end $(date 2>/dev/null) ====="
