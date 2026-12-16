#!/system/bin/sh
# hwc_daemon.sh — ONLY after hwc_probe.sh proved PANEL TEST 3/4 work:
# keep mirroring SurfaceFlinger screenshots into the panel (run as root, e.g. from helper or init).
#   FPS=5 TIMEOUT_MS=5000 HWC_FEED_ARGS="--fit stretch" sh /mnt/vendor/persist/hwc/hwc_daemon.sh &
H=${HWC_STAGE:-/mnt/vendor/persist/hwc}
exec >>"$H/daemon.out" 2>&1
echo "==== hwc daemon start $(date 2>/dev/null) ===="
while true; do
  "$H/mirror" feed --source screencap --secs 0 --fps "${FPS:-5}" --timeout-ms "${TIMEOUT_MS:-5000}" ${HWC_FEED_ARGS:-}
  echo "[daemon] mirror feed exited rc=$? at $(date 2>/dev/null); restart in 2 s"
  sleep 2
done
