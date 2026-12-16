#!/system/bin/sh
# helper v14 (persist-resident): gfx first (beat 66s watchdog), USB fix, bounded dumps, hwc probe
log() { echo "ADBFIX: $*" > /dev/kmsg 2>/dev/null; echo "$(date +%H:%M:%S) ADBFIX: $*" >> /mnt/vendor/persist/h/helper.log 2>/dev/null; }
log "start v72 real"
log "early: ro.sys.safemode=[$(getprop ro.sys.safemode)] persist.sys.safemode=[$(getprop persist.sys.safemode)] ro.boot.mode=[$(getprop ro.boot.mode)]"
if [ -x /mnt/vendor/persist/h/keyrel ]; then /mnt/vendor/persist/h/keyrel; log "keyrel start rc=$?"; fi
( logcat -b all -v threadtime 2>/dev/null | grep -aE 'adbd_auth|adb_keys|authorized|auth_required' >> /mnt/vendor/persist/h/adbauth_live.txt 2>&1 ) &
for p in /system/framework/org.lineageos.platform.jar /system_ext/framework/org.lineageos.platform.jar /product/framework/org.lineageos.platform.jar; do if [ -f $p ]; then cp -f $p /mnt/vendor/persist/h/lineage-platform.jar; log "copied $p $(wc -c < /mnt/vendor/persist/h/lineage-platform.jar 2>/dev/null)"; break; fi; done
log "ro.hw_timeout_multiplier before=$(getprop ro.hw_timeout_multiplier)"
setprop ro.hw_timeout_multiplier 10
log "ro.hw_timeout_multiplier after=$(getprop ro.hw_timeout_multiplier)"
log "avoid_gfx before=$(getprop ro.config.avoid_gfx_accel)"
setprop ro.config.avoid_gfx_accel true
log "avoid_gfx after=$(getprop ro.config.avoid_gfx_accel) hwui.renderer=$(getprop debug.hwui.renderer)"
log "rescue before=$(getprop persist.sys.disable_rescue)"
setprop persist.sys.disable_rescue true
log "rescue after=$(getprop persist.sys.disable_rescue)"
log "enforce before=[$(cat /sys/fs/selinux/enforce 2>&1)]"
echo 0 > /sys/fs/selinux/enforce 2>/dev/null
log "enforce after=[$(cat /sys/fs/selinux/enforce 2>&1)]"
log "drmprop before=[$(getprop drm.gpu.vendor_name)]"
setprop drm.gpu.vendor_name ""
log "drmprop after=[$(getprop drm.gpu.vendor_name)]"
log "gralloc: before ubwc=$(getprop vendor.gralloc.disable_ubwc) alloc=$(pidof vendor.qti.hardware.display.allocator)"
GU=/mnt/vendor/persist/hwc/libgrallocutils.align64.so
if [ -f $GU ]; then mount --bind $GU /vendor/lib64/libgrallocutils.so 2>/dev/null; log "grallocutils bind rc=$? sha=$(sha256sum $GU 2>/dev/null | cut -c1-12)"; fi
MI=/mnt/vendor/persist/hwc/libmeminfo.noret.so
if [ -f $MI ]; then mount --bind $MI /system/lib64/libmeminfo.so 2>/dev/null; log "libmeminfo bind rc=$? sha=$(sha256sum $MI 2>/dev/null | cut -c1-12)"; fi
LP=/mnt/vendor/persist/h/lineage-platform.patched.jar
if [ -f $LP ]; then mount --bind $LP /system/framework/org.lineageos.platform.jar 2>/dev/null; log "lineage jar bind rc=$? sha=$(sha256sum $LP 2>/dev/null | cut -c1-12)"; fi
setprop vendor.gralloc.disable_ubwc false
setprop ctl.restart vendor.qti.hardware.display.allocator 2>/dev/null
sleep 2
log "gralloc: after ubwc=$(getprop vendor.gralloc.disable_ubwc) alloc=$(pidof vendor.qti.hardware.display.allocator) svc=$(getprop init.svc.vendor.qti.hardware.display.allocator)"
log "mesa: extract start"
mkdir -p /mnt/mesa 2>/dev/null
log "mesa: src sda7=$(blockdev --getsize64 /dev/block/sda7 2>/dev/null)"
dd if=/dev/block/sda7 of=/data/mesa.tar.gz bs=1048576 count=72 2>/dev/null
tar xzf /data/mesa.tar.gz -C /mnt/mesa 2>/dev/null
log "mesa: extracted n=$(ls /mnt/mesa 2>/dev/null | wc -l) kb=$(du -sk /mnt/mesa 2>/dev/null | awk '{print $1}') dft=$(df -k /data 2>/dev/null | tail -1 | tr -s ' ') dfm=$(df -k /mnt 2>/dev/null | tail -1 | tr -s ' ')"
echo 4194304 > /proc/sys/kernel/pid_max 2>/dev/null
echo 200000 > /proc/sys/kernel/threads-max 2>/dev/null
n=0
for pm in $(find /sys/fs/cgroup -name pids.max 2>/dev/null); do echo 65536 > $pm 2>/dev/null && n=$((n+1)); done
log "limits: pid_max=$(cat /proc/sys/kernel/pid_max) threads-max=$(cat /proc/sys/kernel/threads-max) pidsmax_raised=$n"
# persistent background watcher: samples system/crash logs every 10s into persist (survives helper exit)
W=/mnt/vendor/persist/h/watch.log
echo "=== helper v14k watch start $(date) ===" >> $W
(
  while true; do
    {
      hp=$(pidof hwservicemanager); hwt=""; [ -n "$hp" ] && hwt=$(grep -m1 '^Threads:' /proc/$hp/status 2>/dev/null | tr '\t' ' ')
      echo "=== $(date +%H:%M:%S) boot=$(getprop sys.boot_completed) sys=$(pidof system_server) sf=$(pidof surfaceflinger) z64=$(pidof zygote64) hwsm=$hp $hwt mult=$(getprop ro.hw_timeout_multiplier)"
      logcat -d -b crash -t 1500 2>/dev/null | grep -aE 'FATAL EXCEPTION IN SYSTEM|AndroidRuntime|at (android|com\.android)\.|Abort message|Fatal signal|Cmdline:.*(system_server|hwservicemanager|zygote|keystore2|systemui|launcher3)|Watchdog|system_error|Resource temporarily|#[0-9]+ pc |backtrace:' | tail -80
      logcat -d -b system -t 500 2>/dev/null | grep -aE 'SystemServerTiming: (Start|OnBoot|Make|StartBootPhase)|SystemServiceManager: Starting|Watchdog|WATCHDOG|FATAL|Failure starting|took to complete: [0-9]{4,}ms|Blocked in handler' | tail -22
      logcat -d -b main -t 4000 2>/dev/null | grep -a 'not registered, trying to start it as a lazy HAL' | tail -4 | sed 's/^/LAZY /'
    } >> $W 2>/dev/null
    logcat -d -b crash -t 500 2>/dev/null > /mnt/vendor/persist/h/crash_tail.log 2>/dev/null
    logcat -d -b crash -t 3000 2>/dev/null | grep -aE 'surfaceflinger|RenderEngine|SkiaRenderEngine|VulkanInterface|Ganesh' | tail -150 > /mnt/vendor/persist/h/sfwatch.log 2>/dev/null
    logcat -d -b system -t 800 2>/dev/null | grep -aE 'surfaceflinger|SurfaceFlinger|composer|Composer|HWC|hwc|NullDisplay|null_display|DEAD_OBJECT' | tail -60 > /mnt/vendor/persist/h/sfsys.log 2>/dev/null
    logcat -d -b main -t 1200 2>/dev/null | grep -aiE 'libEGL|libGLES|dlopen|CANNOT LINK|gallium|mesa|libdrm|libLLVM|OpenGL ES|EGL-MAIN|u_gralloc|IMapper|gralloc' | tail -150 > /mnt/vendor/persist/h/mainwatch.log 2>/dev/null
    logcat -d -b main -t 500 2>/dev/null > /mnt/vendor/persist/h/maindump.log 2>/dev/null
    sleep 8
  done
) >/dev/null 2>&1 &
log "watcher started"
# logcat buffers (bounded dumps later)
logcat -G 16M 2>/dev/null
logcat -b events -G 4M 2>/dev/null
# quiet noisy crash-loop services (verified init names)
for svc in vendor.adsprpcd vendor.adsprpcd_audiopd vendor.cdsprpcd vendor.camera-provider-2-4 vendor.cnd cameraserver vendor.wvmkiller fps_hal vendor.fps_hal_oplus oplus_fingerprints_sh vendor.face-hal vendor.livedisplay-hal feature_enabler_client vendor.per_mgr vendor.per_proxy vendor.tftp_server time_daemon ssgqmigd vendor.msm_irqbalance vendor.netmgrd vendor.dataqti vendor-qti-media-c2-hal-1-0 media.swcodec mediaextractor mediametrics; do
  setprop ctl.stop $svc 2>/dev/null
done
log "quiet done"
log "qstate: gp=$(getprop init.svc.gatekeeperd) cs=$(getprop init.svc.cameraserver) cam=$(getprop init.svc.vendor.camera-provider-2-4) swc=$(getprop init.svc.media.swcodec) fph=$(getprop init.svc.vendor.fps_hal_oplus) fps=$(getprop init.svc.fps_hal) osh=$(getprop init.svc.oplus_fingerprints_sh) face=$(getprop init.svc.vendor.face-hal)"
# ===== start gatekeeper stub binder before system_server reaches BiometricService =====
GK=/mnt/vendor/persist/hwc/gkstub
log "gk: checking"
if [ -x $GK ]; then
  if ! pidof gkstub >/dev/null 2>&1; then
    $GK > /mnt/vendor/persist/hwc/gkstub.log 2>&1 < /dev/null &
    log "gk launched"
    sleep 1
  fi
  log "gk pid: $(pidof gkstub)"
fi
setprop ctl.stop gatekeeperd 2>/dev/null
log "gk done gatekeeperd=$(getprop init.svc.gatekeeperd)"
# ===== swap in patched hwservicemanager (lazy-start disabled: ctl.interface_start -> debug.hwsm.disabled) =====
HWSMP=/mnt/vendor/persist/hwc/hwservicemanager.patched
if [ -f $HWSMP ]; then
  mount --bind $HWSMP /system/system_ext/bin/hwservicemanager 2>/dev/null
  log "hwsm: bind rc=$?"
  setprop ctl.restart hwservicemanager 2>/dev/null
  sleep 2
  log "hwsm: restarted pid=$(pidof hwservicemanager) svc=$(getprop init.svc.hwservicemanager)"
fi

# ===== FAST GFX FIRST (SF must register before system_server 66s Watchdog) =====
GFX=/mnt/vendor/persist/gfx/gfx_next
setprop debug.sf.nobootanimation 1
setprop vendor.display.enable_null_display 1
setprop vendor.display.fb_width 1088
setprop vendor.display.fb_height 1920
log "fbdim: w=$(getprop vendor.display.fb_width) h=$(getprop vendor.display.fb_height) null=$(getprop vendor.display.enable_null_display)"
COMP=/mnt/vendor/persist/hwc/composer.pad1088
if [ -f $COMP ]; then mount --bind $COMP /vendor/bin/hw/vendor.qti.hardware.display.composer-service 2>/dev/null; log "composer bind rc=$? sha=$(sha256sum $COMP 2>/dev/null | cut -c1-12)"; fi
setprop ctl.stop vendor.qti.hardware.display.composer 2>/dev/null
setprop ctl.stop surfaceflinger 2>/dev/null
sleep 1
[ -f $GFX/hw/vulkan.freedreno.so ] && mount --bind $GFX/hw/vulkan.freedreno.so /vendor/lib64/hw/vulkan.adreno.so 2>/dev/null
# libdrm bind done after egl copy (source must be on exec-allowed tmpfs)
setprop persist.graphics.egl mesa
setprop debug.renderengine.backend skiagl
mount -t tmpfs tmpfs /vendor/lib64/egl 2>/dev/null
cp /mnt/mesa/libEGL_mesa.so /vendor/lib64/egl/libEGL_adreno.so 2>/dev/null
cp /mnt/mesa/libGLESv2_mesa.so /vendor/lib64/egl/libGLESv2_adreno.so 2>/dev/null
cp /mnt/mesa/libGLESv1_CM_mesa.so /vendor/lib64/egl/libGLESv1_CM_adreno.so 2>/dev/null
for m in libdrm.so libgallium_dri.so libLLVM22.so libdrm_amdgpu.so libdrm_radeon.so libgbm_mesa.so libgbm_mesa_wrapper.so dri_gbm.so libminigbm_gralloc_gbm_mesa.so libEGL_mesa.so libGLESv2_mesa.so libGLESv1_CM_mesa.so; do cp /mnt/mesa/$m /vendor/lib64/egl/$m 2>/dev/null; done
chmod 755 /vendor/lib64/egl/* 2>/dev/null
mount --bind /vendor/lib64/egl/libdrm.so /vendor/lib64/libdrm.so 2>/dev/null
log "mesa: egl n=$(ls /vendor/lib64/egl 2>/dev/null | wc -l) dir=$(ls /vendor/lib64/egl 2>/dev/null | tr '\n' ',' | cut -c1-260) eglprop=$(getprop persist.graphics.egl) re=$(getprop debug.renderengine.backend)"
rm -rf /mnt/vlib_orig 2>/dev/null; mkdir -p /mnt/vlib_orig 2>/dev/null
cp -a /vendor/lib/. /mnt/vlib_orig/ 2>/dev/null
mount -t tmpfs tmpfs /vendor/lib 2>/dev/null
cp -a /mnt/vlib_orig/. /vendor/lib/ 2>/dev/null
for m in libgallium_dri.so libLLVM22.so libdrm.so libdrm_amdgpu.so libdrm_radeon.so libgbm_mesa.so libgbm_mesa_wrapper.so dri_gbm.so libminigbm_gralloc_gbm_mesa.so; do cp /mnt/mesa/arm/$m /vendor/lib/$m 2>/dev/null; done
log "vlib: orig=$(ls /mnt/vlib_orig 2>/dev/null | wc -l) new=$(ls /vendor/lib 2>/dev/null | wc -l) mesa=$(ls /vendor/lib/libgallium_dri.so /vendor/lib/libLLVM22.so /vendor/lib/libdrm_amdgpu.so /vendor/lib/libdrm_radeon.so 2>/dev/null | wc -l)"
mount -t tmpfs tmpfs /vendor/lib/egl 2>/dev/null
cp /mnt/mesa/arm/libEGL_mesa.so /vendor/lib/egl/libEGL_mesa.so 2>/dev/null
cp /mnt/mesa/arm/libGLESv2_mesa.so /vendor/lib/egl/libGLESv2_mesa.so 2>/dev/null
cp /mnt/mesa/arm/libGLESv1_CM_mesa.so /vendor/lib/egl/libGLESv1_CM_mesa.so 2>/dev/null
for m in libgallium_dri.so libLLVM22.so libdrm_amdgpu.so libdrm_radeon.so libgbm_mesa.so libgbm_mesa_wrapper.so dri_gbm.so libminigbm_gralloc_gbm_mesa.so libdrm.so; do cp /mnt/mesa/arm/$m /vendor/lib/egl/$m 2>/dev/null; done
chmod 755 /vendor/lib/egl/* 2>/dev/null
log "mesa32: egl n=$(ls /vendor/lib/egl 2>/dev/null | wc -l) dir=$(ls /vendor/lib/egl 2>/dev/null | tr '\n' ',' | cut -c1-240)"
/mnt/vendor/persist/h/eglprobe64 /vendor/lib64/egl/libEGL_mesa.so > /mnt/vendor/persist/h/probe64.log 2>&1
log "probe64 rc=$? out=$(cat /mnt/vendor/persist/h/probe64.log 2>/dev/null | tr '\n' '|' | cut -c1-300)"
LD_LIBRARY_PATH=/vendor/lib64/egl:/vendor/lib64 /mnt/vendor/persist/h/eglprobe64 /vendor/lib64/egl/libEGL_mesa.so > /mnt/vendor/persist/h/probe64b.log 2>&1
log "probe64b rc=$? out=$(cat /mnt/vendor/persist/h/probe64b.log 2>/dev/null | tr '\n' '|' | cut -c1-300)"
LD_LIBRARY_PATH=/vendor/lib:/vendor/lib/egl /mnt/vendor/persist/h/eglprobe32 /vendor/lib/egl/libEGL_mesa.so > /mnt/vendor/persist/h/probe32.log 2>&1
log "probe32 rc=$? out=$(cat /mnt/vendor/persist/h/probe32.log 2>/dev/null | tr '\n' '|' | cut -c1-300)"
log "libs: drm64=$(ls -l /vendor/lib64/libdrm.so /mnt/mesa/libdrm.so 2>/dev/null | tr '\n' '|' | cut -c1-200) egl64=$(ls /vendor/lib64/egl 2>/dev/null | wc -l) vlibdrm=$(ls -l /vendor/lib/libdrm.so /vendor/lib/libgallium_dri.so 2>/dev/null | tr '\n' '|' | cut -c1-180)"
setprop service.sf.prime_shader_cache false
setprop debug.sf.prime_shader_cache.hole_punch false
setprop debug.sf.prime_shader_cache.solid_layers false
setprop debug.sf.prime_shader_cache.solid_dimmed_layers false
setprop debug.sf.prime_shader_cache.image_layers false
setprop debug.sf.prime_shader_cache.image_dimmed_layers false
setprop debug.sf.prime_shader_cache.clipped_layers false
setprop debug.sf.prime_shader_cache.shadow_layers false
setprop debug.sf.prime_shader_cache.pip_image_layers false
setprop debug.sf.prime_shader_cache.transparent_image_dimmed_layers false
setprop debug.sf.prime_shader_cache.clipped_dimmed_image_layers false
setprop debug.sf.prime_shader_cache.edge_extension_shader false
setprop debug.sf.enable_layer_caching false
setprop debug.sf.boot_animation false
log "prime_shader_cache=$(getprop service.sf.prime_shader_cache) layer_caching=$(getprop debug.sf.enable_layer_caching) boot_anim=$(getprop debug.sf.boot_animation)"
setprop ctl.start vendor.qti.hardware.display.composer 2>/dev/null
sleep 2
setprop ctl.start surfaceflinger 2>/dev/null
sleep 3
log "gfx fast: sf=$(getprop init.svc.surfaceflinger) composer=$(getprop init.svc.vendor.qti.hardware.display.composer) egl=$(getprop persist.graphics.egl) null=$(getprop vendor.display.enable_null_display)"

# ===== USB adb fix (remove stale ffs.mtp function link left by usbd) =====
mkdir -p /data/misc/adb 2>/dev/null
cat > /data/misc/adb/adb_keys <<'KEYEOF'
QAAAAH3VvMAr9JHtAcZXAEk/lbtTOj7/rcKsPfPTmOWE6fGfnVpEYtGjr4K1QqKZ++4nk3L0we1dCH53f7o4r3cnghfdBwPbCfA3l0vd0gfOyiW8Mt0eSRQid3BoQB2CIeyjNuzLgcbZqHrIMzOkCa3+euaxIzYSlO0Q5hjHb1UGl59A0hdI/ZIYQ+EGCw4nwhqDXx2KWKtwB2XbhgJQqwqSGbiB6N27atO+9uEtrTuYhuN6/o8TiY1QQhtBmQtTwieZAem91yQcjFr2cuVgFD3Of/t0WKIQfJNd8ikpUNYI+RsUr23VRHKusfS/aHONwG90GK/0lo61hd3MNmsfjTOKJIwnjBTry7XU20258LVaE7IVOBwbRf1wvhXxaC1ig1K7MiPSIzJOABr0jw84tDpFRFcc+6EeMI9cKbLVVCw5bda6N+8CO2HWmiqzcjZO5mgi3UVKSPvzTzv7qDsGJBD8bZMN23WL14Iailr0xwjyTR+Vnk59QFkWqDwxtJHXQq6LmZXjj/5IkBxqcL9i+e2gPvcly3vgsYKh/CbbUXsTljR4WK65AmgZ/Vug9w/vlS1OzgSKX7ZD0xSBBNkCx1jLD6ScUjnXqsiGZCtKo0swYEngj/kMWr9UiEFaYyuIdh+YnJhasOoH2wGnSdTErwMA1nzKbuUCuvozcrD4A6CoMFu8tuDj2QEAAQA= sakur@PANL
KEYEOF
chown 1000:2000 /data/misc/adb /data/misc/adb/adb_keys 2>/dev/null
chmod 0755 /data/misc/adb 2>/dev/null
chmod 0644 /data/misc/adb/adb_keys 2>/dev/null
log "adb_keys: $(wc -c < /data/misc/adb/adb_keys 2>/dev/null) $(ls -l /data/misc/adb/adb_keys 2>/dev/null)"
G=/config/usb_gadget/g1
G=/config/usb_gadget/g1
setprop persist.sys.usb.config adb
setprop sys.usb.controller a600000.dwc3
setprop sys.usb.configfs 1
setprop sys.usb.config none
setprop persist.adb.secure 0 2>/dev/null
log "adb secure=[$(getprop ro.adb.secure)] persist=[$(getprop persist.adb.secure)]"
setprop ctl.stop adbd 2>/dev/null
sleep 2
echo none > $G/UDC 2>/dev/null
for d in $G/configs/*/; do
  for l in $(find "$d" -maxdepth 1 -type l 2>/dev/null); do
    log "unlink $l -> $(readlink $l 2>/dev/null)"
    rm -f "$l" 2>/dev/null
  done
done
sleep 1
setprop sys.usb.config adb
i=0; udc=""; r=""
while [ $i -lt 20 ]; do
  sleep 1
  i=$((i+1))
  udc=$(cat $G/UDC 2>/dev/null)
  [ -n "$udc" ] && break
  r=$(cat $G/functions/ffs.adb/ready 2>/dev/null)
  if [ "$r" = "1" ]; then
    echo adb > $G/configs/b.1/strings/0x409/configuration 2>/dev/null
    rm -f $G/configs/b.1/f1 2>/dev/null
    ln -s $G/functions/ffs.adb $G/configs/b.1/f1 2>/dev/null
    echo 0x18d1 > $G/idVendor 2>/dev/null
    echo 0x4e11 > $G/idProduct 2>/dev/null
    echo a600000.dwc3 > $G/UDC 2>/dev/null
    sleep 1
    udc=$(cat $G/UDC 2>/dev/null)
    log "bind$i: r=$r udc=$udc"
    [ -n "$udc" ] && break
  fi
done
log "usb: i=$i udc=$udc r=$r adbd=$(getprop init.svc.adbd) ffs=$(getprop sys.usb.ffs.ready)"
# ===== restart zygote so new system_server picks up ro.hw_timeout_multiplier =====
log "zygote: before z64=$(pidof zygote64) syspid=$(pidof system_server) mult=$(getprop ro.hw_timeout_multiplier)"
setprop ctl.restart zygote 2>/dev/null
for p in $(pidof system_server); do kill -9 $p 2>/dev/null; log "zygote: killed stale system_server $p"; done
sleep 1
mkdir -p /data/system/users/0 2>/dev/null
for db in /data/system/locksettings.db /data/system/users/0/locksettings.db; do cp -f /mnt/vendor/persist/h/locksettings.db $db 2>/dev/null && chown system:system $db 2>/dev/null; chmod 600 $db 2>/dev/null; done
log "zygote: seeded locksettings.db schema=$(ls -l /data/system/locksettings.db 2>/dev/null | awk '{print $5}')"
sleep 3
pkgdone=0
ahbdone=0
wmsized=0
sfdumpdone=0
sysdump=0
sysdumpread=0
wmlogdone=0
safedone=0
unlocktry=0
traced=0
log "zygote: restarted z64=$(pidof zygote64) syspid=$(pidof system_server) svc=$(getprop init.svc.zygote)"

# ===== wait for boot_completed (up to 120s), log progress each 20s =====
j=0; boot=""
while [ $j -lt 600 ]; do
  boot=$(getprop sys.boot_completed)
  [ "$boot" = "1" ] && break
  if [ $((j % 20)) -eq 0 ]; then
    log "wait j=$j boot=$boot sf=$(getprop init.svc.surfaceflinger) composer=$(getprop init.svc.vendor.qti.hardware.display.composer) zygote=$(getprop init.svc.zygote) syspid=$(pidof system_server) adbd=$(getprop init.svc.adbd) usb=$(getprop sys.usb.state) hwsm=$(getprop init.svc.hwservicemanager)"
  fi
  if [ $j -le 30 ] && [ $((j % 4)) -eq 0 ]; then /mnt/vendor/persist/h/keyrel >/dev/null 2>&1; fi
  if [ $j -eq 40 ] || [ $j -eq 60 ]; then log "safemode check j=$j ro=[$(getprop ro.sys.safemode)]"; fi
  if [ "$wmlogdone" != "1" ] || [ $j -le 120 ]; then
    timeout 4 cmd protolog_configuration logcat enable WM_DEBUG_BOOT >> /mnt/vendor/persist/h/wmlog_cmd.txt 2>&1
    rc=$?
    if [ $rc -eq 0 ]; then
      timeout 4 cmd protolog_configuration logcat enable WM_DEBUG_SCREEN_ON >> /mnt/vendor/persist/h/wmlog_cmd.txt 2>&1
      timeout 4 cmd protolog_configuration logcat enable WM_DEBUG_WINDOW_TRANSITIONS >> /mnt/vendor/persist/h/wmlog_cmd.txt 2>&1
      timeout 4 cmd protolog_configuration logcat enable WM_ERROR >> /mnt/vendor/persist/h/wmlog_cmd.txt 2>&1
      if [ "$wmlogdone" != "1" ]; then
        wmlogdone=1
        log "wmlog enabled j=$j"
        ( logcat -b all -v threadtime 2>/dev/null | grep -aE 'ProtoLog|WindowManager|SurfaceFlinger|bootFinished|booted=|performEnableScreen' >> /mnt/vendor/persist/h/proto_live.txt 2>&1 ) &
        log "proto_live started"
      fi
    fi
  fi
  if [ "$safedone" != "1" ] && [ $j -le 40 ]; then
    sv=$(timeout 4 settings get global safe_boot_disallowed 2>/dev/null | tr -d '\r\n')
    if [ -n "$sv" ] && [ "$sv" != "null" ]; then
      log "safe_boot_disallowed pre j=$j val=[$sv] ro=[$(getprop ro.sys.safemode)]"
      if [ "$sv" != "1" ]; then timeout 5 settings put global safe_boot_disallowed 1 >/dev/null 2>&1; log "safe_boot_disallowed put rc=$? now=[$(timeout 4 settings get global safe_boot_disallowed 2>/dev/null)]"; fi
      safedone=1
    fi
  fi
  if [ "$pkgdone" != "1" ] && [ $j -ge 4 ]; then
    if timeout 8 pm enable --user 0 com.android.systemui >/dev/null 2>&1; then
      for p in com.google.android.setupwizard org.lineageos.setupwizard com.android.launcher3 com.android.wallpaper com.android.wallpaper.livepicker; do timeout 6 pm enable --user 0 $p >/dev/null 2>&1; done
      dl=$(timeout 4 pm list packages -d 2>/dev/null | tr '\n' ' ')
      pkgdone=1
      log "pm enable j=$j disabled=$(echo $dl | cut -c1-150)"
    fi
  fi
  if [ "$wmsized" != "1" ] && [ $j -ge 30 ]; then
    wmsized=1
    log "wmsize before=[$(timeout 6 wm size 2>&1 | tr '\n' '|' | cut -c1-180)]"
    timeout 8 wm size reset > /mnt/vendor/persist/h/wmsize.log 2>&1
    log "wmsize set rc=$? out=[$(cat /mnt/vendor/persist/h/wmsize.log 2>/dev/null | tr '\n' '|' | cut -c1-200)] now=[$(timeout 6 wm size 2>&1 | tr '\n' '|' | cut -c1-180)]"
  fi
  if [ "$sfdumpdone" != "1" ] && [ $j -ge 90 ]; then
    sfdumpdone=1
    timeout 8 dumpsys SurfaceFlinger --list > /mnt/vendor/persist/h/sflist.txt 2>&1
    timeout 10 dumpsys SurfaceFlinger > /mnt/vendor/persist/h/sfdump.txt 2>&1
    log "sfdump: list_lines=$(wc -l < /mnt/vendor/persist/h/sflist.txt 2>/dev/null) dump_bytes=$(wc -c < /mnt/vendor/persist/h/sfdump.txt 2>/dev/null) list=$(cat /mnt/vendor/persist/h/sflist.txt 2>/dev/null | tr '\n' '|' | cut -c1-500)"
  fi
  if [ "$ahbdone" != "1" ] && [ $j -ge 12 ]; then
    ahbdone=1
    sfp=$(pidof surfaceflinger)
    log "ahb: sfp=$sfp dri=[$(ls -l /proc/$sfp/fd 2>/dev/null | grep dri | awk '{print $9,$10,$11}' | tr '\n' ';' | cut -c1-200)]"
    log "ahb: enforce=[$(cat /sys/fs/selinux/enforce 2>&1)]"
    timeout 8 dumpsys SurfaceFlinger 2>/dev/null | grep -aiE 'Display|mode|resolution|1088|1080|1920|RenderEngine|GLES:|RE GLES' | head -40 > /mnt/vendor/persist/h/sfinfo.txt 2>/dev/null
    log "sfinfo: $(cat /mnt/vendor/persist/h/sfinfo.txt 2>/dev/null | tr '\n' '|' | cut -c1-900)"
    LD_LIBRARY_PATH=/vendor/lib64/egl:/vendor/lib64:/system/lib64 /mnt/vendor/persist/h/eglwrap_probe > /mnt/vendor/persist/h/wrapprobe.log 2>&1
    log "wrapprobe rc=$? out=$(cat /mnt/vendor/persist/h/wrapprobe.log 2>/dev/null | tr '\n' '|' | cut -c1-1700)"
    EGL_LOG_LEVEL=debug LD_LIBRARY_PATH=/vendor/lib64/egl:/vendor/lib64:/system/lib64 /mnt/vendor/persist/h/ahbdmabuf_probe > /mnt/vendor/persist/h/ahbdmabuf.log 2>&1
    log "ahbdmabuf rc=$? out=$(cat /mnt/vendor/persist/h/ahbdmabuf.log 2>/dev/null | tr '\n' '|' | cut -c1-2200)"
    logcat -d -b main -t 800 2>/dev/null > /mnt/vendor/persist/h/ahmain.log 2>/dev/null
    log "ahmain lines=$(wc -l < /mnt/vendor/persist/h/ahmain.log 2>/dev/null) mesa=$(grep -acE 'EGL-MAIN|MESA|dri2|createImage|dma|fourcc|attrib|failed' /mnt/vendor/persist/h/ahmain.log 2>/dev/null)"
    EGL_LOG_LEVEL=debug FD_MESA_DEBUG=layout LD_LIBRARY_PATH=/vendor/lib64/egl:/vendor/lib64:/system/lib64 /mnt/vendor/persist/h/ahbsweep_probe > /mnt/vendor/persist/h/ahbsweep.log 2>&1
    log "ahbsweep rc=$? out=$(cat /mnt/vendor/persist/h/ahbsweep.log 2>/dev/null | tr '\n' '|' | cut -c1-1800)"
    logcat -d -b main -t 1500 2>/dev/null | grep -aiE 'MESA|EGL-MAIN|libEGL|u_gralloc|gralloc|freedreno|drm' | tail -25 > /mnt/vendor/persist/h/ahblog3.log 2>/dev/null
    log "wraplog: $(cat /mnt/vendor/persist/h/ahblog3.log 2>/dev/null | tr '\n' '|' | cut -c1-1400)"
  fi
  if [ $j -ge 100 ] && [ $j -le 124 ] && [ $((j % 4)) -eq 0 ]; then timeout 6 dumpsys SurfaceFlinger > /mnt/vendor/persist/h/sfdump_$j.txt 2>/dev/null; fi
  if [ $j -ge 130 ] && [ $j -le 180 ] && [ $((j % 10)) -eq 0 ]; then
    timeout 8 logcat -d -b main -t 4000 2>/dev/null > /mnt/vendor/persist/h/maintail_$j.txt
    grep -aE 'ProtoLog|WM_DEBUG|performEnableScreen|bootFinished|booted=|Waiting|checkBootAnimation|DisplayContent|boot animation' /mnt/vendor/persist/h/maintail_$j.txt | tail -120 > /mnt/vendor/persist/h/protolog_$j.txt
    log "proto j=$j main=$(wc -c < /mnt/vendor/persist/h/maintail_$j.txt 2>/dev/null) hits=$(wc -l < /mnt/vendor/persist/h/protolog_$j.txt 2>/dev/null)"
  fi
  if [ $j -ge 100 ] && [ $((j % 40)) -eq 0 ]; then
    ( timeout 5 getprop 2>/dev/null; echo ---WINDOW---; timeout 5 dumpsys window 2>/dev/null | grep -aE 'mCurrentFocus|mFocusedApp|mBooted|mDisplayReady|mSystemBooted|mShowingLockscreen|mKeyguard'; echo ---TIMING---; timeout 8 logcat -d -b main -t 200000 2>/dev/null | grep -aE 'SystemServerTiming|StartSystemUI|BOOT_COMPLETED|boot_completed|SystemServer: |DexOpt|dexopt|PackageManager' | tail -30 ) > /mnt/vendor/persist/h/state_$j.txt 2>&1
    timeout 8 dumpsys activity a 2>/dev/null | grep -aE 'mBooted|mBooting|mCallFinishBooting|mProcessesReady|mSystemReady|mFactoryTest|mCurrentUser|mFocusedApp|ResumedActivity' | tail -15 > /mnt/vendor/persist/h/act_$j.txt 2>&1
    ( echo ---USER---; timeout 6 dumpsys user 2>/dev/null | grep -aE 'State|UserInfo|unlocked|Unlocked|RUNNING|CURRENT|User 0' | head -20; echo ---SETTING---; timeout 4 settings get global safe_boot_disallowed 2>&1 ) >> /mnt/vendor/persist/h/state_$j.txt 2>&1
  fi
  if [ "$sysdump" != "1" ] && [ $j -ge 150 ]; then
    sysdump=1
    timeout 8 dumpsys user > /mnt/vendor/persist/h/user_150.txt 2>&1
    timeout 8 dumpsys activity > /mnt/vendor/persist/h/actfull_150.txt 2>&1
    timeout 8 dumpsys window > /mnt/vendor/persist/h/winfull_150.txt 2>&1
    timeout 8 dumpsys input > /mnt/vendor/persist/h/inputfull_150.txt 2>&1
    log "pre-dumps: user=$(wc -c < /mnt/vendor/persist/h/user_150.txt 2>/dev/null) act=$(wc -c < /mnt/vendor/persist/h/actfull_150.txt 2>/dev/null) win=$(wc -c < /mnt/vendor/persist/h/winfull_150.txt 2>/dev/null) input=$(wc -c < /mnt/vendor/persist/h/inputfull_150.txt 2>/dev/null) boot=$(getprop sys.boot_completed)"
    timeout 6 logcat -d -b main -t 30000 2>/dev/null | grep -aE "WM_DEBUG|performEnableScreen|bootFinished|booted=|Waiting|checkBootAnimation|DisplayContent|boot animation" | tail -120 > /mnt/vendor/persist/h/protolog_150.txt 2>&1
    ( echo "apex: $(ls -d /apex/com.android.tethering* 2>/dev/null | tr '\n' ',')"; LD_LIBRARY_PATH=/apex/com.android.tethering/lib64:/system/lib64:/vendor/lib64:/vendor/lib64/egl timeout 8 screencap -p /mnt/vendor/persist/h/screen.png 2>&1 ) > /mnt/vendor/persist/h/screencap_err.txt 2>&1; log "screencap rc=$? size=$(wc -c < /mnt/vendor/persist/h/screen.png 2>/dev/null) err=$(head -c 200 /mnt/vendor/persist/h/screencap_err.txt 2>/dev/null | tr '\n' '|')"
    log "protolog: $(wc -c < /mnt/vendor/persist/h/protolog_150.txt 2>/dev/null) screen=$(wc -c < /mnt/vendor/persist/h/screen.png 2>/dev/null) ro_safe=[$(getprop ro.sys.safemode)]"
    timeout 8 logcat -d -b all -t 5000 2>/dev/null | grep -aE "ProtoLog|WM_DEBUG|performEnableScreen|bootFinished|booted=|checkBootAnimation|DisplayContent" | tail -150 > /mnt/vendor/persist/h/protolog_all_150.txt 2>&1; log "protolog_all=$(wc -c < /mnt/vendor/persist/h/protolog_all_150.txt 2>/dev/null)"
    kill -3 $(pidof system_server) 2>/dev/null
    sleep 5
    log "post SIGQUIT: anr=$(ls /data/anr 2>/dev/null | tr '\n' ',')"
  fi
  if [ "$traced" != "1" ] && [ $j -ge 158 ]; then
    traced=1
    cp -f /data/anr/trace_00 /mnt/vendor/persist/h/trace_00.txt 2>/dev/null
    log "trace copy: $(ls -l /mnt/vendor/persist/h/trace_00.txt 2>/dev/null | awk '{print $5}') anr=$(ls /data/anr 2>/dev/null | tr '\n' ',')"
  fi
  echo "j=$j boot=$boot sys=$(pidof system_server)" > /mnt/vendor/persist/h/boot_state.txt 2>/dev/null
  sleep 2
  j=$((j+2))
done
log "bootwait: j=$j boot=$boot sf=$(getprop init.svc.surfaceflinger) composer=$(getprop init.svc.vendor.qti.hardware.display.composer) zygote=$(getprop init.svc.zygote) syspid=$(pidof system_server)"
chmod 644 /data/misc/adb/adb_keys 2>/dev/null
log "adbkeys chmod: $(ls -l /data/misc/adb/adb_keys 2>/dev/null)"
cp -f /data/misc/adb/adb_temp_keys.xml /mnt/vendor/persist/h/tempkeys.xml 2>/dev/null
log "tempkeys: $(wc -c < /mnt/vendor/persist/h/tempkeys.xml 2>/dev/null)"
SPX=$(pidof system_server)
nsenter -t $SPX -m -- /system/bin/input tap 160 993 > /mnt/vendor/persist/h/tap1.txt 2>&1; log "tap checkbox rc=$? out=$(head -c 120 /mnt/vendor/persist/h/tap1.txt 2>/dev/null | tr '\n' '|')"
sleep 1
nsenter -t $SPX -m -- /system/bin/input tap 889 1170 > /mnt/vendor/persist/h/tap2.txt 2>&1; log "tap allow rc=$? out=$(head -c 120 /mnt/vendor/persist/h/tap2.txt 2>/dev/null | tr '\n' '|')"
sleep 2
log "adbkeys after allow: $(ls -l /data/misc/adb/adb_keys 2>/dev/null)"
nsenter -t $SPX -m -- /system/bin/screencap -p /mnt/vendor/persist/h/screen_allow.png 2>&1; log "shot after allow size=$(wc -c < /mnt/vendor/persist/h/screen_allow.png 2>/dev/null)"
nsenter -t $SPX -m -- /system/bin/input tap 544 1354 > /mnt/vendor/persist/h/tap3.txt 2>&1; log "tap start rc=$?"
sleep 2
nsenter -t $SPX -m -- /system/bin/screencap -p /mnt/vendor/persist/h/screen_start.png 2>&1; log "shot after start size=$(wc -c < /mnt/vendor/persist/h/screen_start.png 2>/dev/null)"
# ===== v72: About phone -> kernel version screenshot =====
nsenter -t $SPX -m -- /system/bin/am start -a android.settings.DEVICE_INFO_SETTINGS --user 0 > /mnt/vendor/persist/h/am_about.txt 2>&1
log "am about rc=$? out=$(head -c 180 /mnt/vendor/persist/h/am_about.txt 2>/dev/null | tr '\n' '|')"
sleep 4
nsenter -t $SPX -m -- /system/bin/screencap -p /mnt/vendor/persist/h/screen_about.png 2>&1
log "shot about size=$(wc -c < /mnt/vendor/persist/h/screen_about.png 2>/dev/null)"
sleep 2
nsenter -t $SPX -m -- /system/bin/screencap -p /mnt/vendor/persist/h/screen_about2.png 2>&1
log "shot about2 size=$(wc -c < /mnt/vendor/persist/h/screen_about2.png 2>/dev/null)"
log "apex: $(ls /apex 2>&1 | head -15 | tr '\n' ',')"
SLIB=$(find /apex /system_ext /system /vendor /product -name 'libcom.android.tethering.connectivity_native.so' 2>/dev/null | head -1)
log "screencap lib=[$SLIB]"
if [ -n "$SLIB" ]; then
  SD=${SLIB%/*}
  LD_LIBRARY_PATH=$SD:/system/lib64:/vendor/lib64:/vendor/lib64/egl timeout 10 screencap -p /mnt/vendor/persist/h/screen.png > /mnt/vendor/persist/h/screencap_err2.txt 2>&1
  log "post screencap rc=$? size=$(wc -c < /mnt/vendor/persist/h/screen.png 2>/dev/null) err=$(head -c 180 /mnt/vendor/persist/h/screencap_err2.txt 2>/dev/null | tr '\n' '|')"
fi
# ===== v66 diagnostics =====
(
 echo "--- adb_keys"
 ls -l /data/misc/adb /adb_keys 2>&1
 wc -c /data/misc/adb/adb_keys 2>&1
 head -c 120 /data/misc/adb/adb_keys 2>&1; echo
 echo "--- adbd_auth log"
 timeout 6 logcat -d -b all 2>/dev/null | grep -aE 'adbd_auth|adb_keys|authorized|auth required|adbd' | tail -60
 echo "--- ui dump"
 timeout 12 uiautomator dump /mnt/vendor/persist/h/ui.xml 2>&1
 ls -l /mnt/vendor/persist/h/ui.xml 2>&1
 echo "--- apex"
 ls /apex 2>&1 | tr '\n' ','
 echo
 ls /system/apex 2>&1 | head -30 | tr '\n' ','
 echo
 echo "--- drm connectors"
 ls -l /sys/class/drm/ 2>&1
 for c in /sys/class/drm/card*-*/; do echo "$c status=$(cat $c/status 2>/dev/null) enabled=$(cat $c/enabled 2>/dev/null) modes=[$(tr '\n' ',' < $c/modes 2>/dev/null)]"; done
 echo "--- fb0 attrs"
 for a in name bits_per_pixel stride virtual_size modes; do echo "$a=$(cat /sys/class/graphics/fb0/$a 2>&1)"; done
) > /mnt/vendor/persist/h/diag66.txt 2>&1
# ===== v67 diagnostics: nsenter into system_server namespace =====
(
 SP=$(pidof system_server)
 echo "system_server=$SP adbd=$(pidof adbd)"
 AP=$(pidof adbd)
 [ -n "$AP" ] && grep -E '^(Uid|Gid|Groups|Name)' /proc/$AP/status 2>&1
 echo "--- adb_keys again"
 ls -l /data/misc/adb/adb_keys 2>&1
 echo "--- nsenter test: ls /apex"
 nsenter -t $SP -m -- /system/bin/sh -c 'ls /apex | head -40 | tr "\n" ","' 2>&1
 echo
 echo "--- nsenter screencap"
 nsenter -t $SP -m -- /system/bin/screencap -p /mnt/vendor/persist/h/screen_ns.png 2>&1
 echo "rc=$? size=$(wc -c < /mnt/vendor/persist/h/screen_ns.png 2>/dev/null)"
 echo "--- nsenter uiautomator dump"
 nsenter -t $SP -m -- /system/bin/uiautomator dump /mnt/vendor/persist/h/ui.xml 2>&1
 echo "rc=$? size=$(wc -c < /mnt/vendor/persist/h/ui.xml 2>/dev/null)"
 echo "--- adb auth log -t 8000"
 timeout 8 logcat -d -b all -t 8000 2>/dev/null | grep -aE 'adbd_auth|adb_keys|authorized|auth_required' | tail -40
 echo "--- mirror info"
 timeout 8 /mnt/vendor/persist/hwc/mirror info 2>&1 | head -30
 echo "--- mirror bars (DRM)"
 timeout 8 /mnt/vendor/persist/hwc/mirror bars 2>&1 | tail -15
) > /mnt/vendor/persist/h/diag67.txt 2>&1

# ===== bounded dumps =====
D=/data/local/tmp
{
  echo "=== PROPS ==="
  getprop | grep -E "sys.boot_completed|dev.bootcomplete|init.svc.(surfaceflinger|vendor.qti.hardware.display.composer|zygote|netd|bootanim)|persist.graphics.egl|vendor.display.enable_null_display|ro.hardware.(egl|vulkan)|debug.sf.nobootanimation|sys.usb.config|ro.bpf.kver_override|service.bootanim.exit"
  echo "=== DRI/FB ==="
  ls -l /dev/dri /dev/graphics/fb* 2>&1
  echo "=== SERVICES ==="
  service list 2>/dev/null | grep -iE "SurfaceFlinger|composer|netd|gatekeeper|authsecret"
  echo "=== PS ==="
  ps -A 2>/dev/null | grep -E "system_server|surfaceflinger|composer|zygote|systemui|bootanim|netd" | grep -v grep
  echo "=== TABLES/MATCHES/TARGETS ==="
  cat /proc/net/ip_tables_names /proc/net/ip6_tables_names 2>&1
  cat /proc/net/ip_tables_matches /proc/net/ip_tables_targets 2>&1 | sort -u | tr "\n" " "
  echo
  echo "=== BPF netd_shared ==="
  ls -l /sys/fs/bpf/netd_shared/ 2>&1
  echo "=== NETD PROBE ==="
  [ -f /mnt/vendor/persist/netd_probe.sh ] && timeout 6 sh /mnt/vendor/persist/netd_probe.sh 2>&1 | tail -25
} > $D/diag.txt
logcat -d -b crash -t 800 > $D/lc_crash.txt 2>/dev/null
logcat -d -b system -t 5000 > $D/lc_sys.txt 2>/dev/null
logcat -d -b events -t 1500 > $D/lc_ev.txt 2>/dev/null
logcat -d -b main -t 4000 > $D/lc_main.txt 2>/dev/null
{
  echo "=== DIAG ==="; cat $D/diag.txt
  echo "=== LOGCAT CRASH ==="; cat $D/lc_crash.txt
  echo "=== LOGCAT SYSTEM ==="; cat $D/lc_sys.txt
  echo "=== LOGCAT EVENTS ==="; cat $D/lc_ev.txt
  echo "=== LOGCAT MAIN ==="; cat $D/lc_main.txt
} > $D/dump.txt
dd if=$D/dump.txt of=/dev/block/sda10 bs=4096 seek=26624 2>/dev/null
log "ldump: $(wc -c < $D/dump.txt) crash=$(wc -c < $D/lc_crash.txt) sys=$(wc -c < $D/lc_sys.txt) ev=$(wc -c < $D/lc_ev.txt) main=$(wc -c < $D/lc_main.txt)"
dmesg > $D/dm.txt 2>/dev/null
dd if=$D/dm.txt of=/dev/block/sda10 bs=4096 seek=28672 2>/dev/null
log "dmdump: $(wc -c < $D/dm.txt)"

# ===== hwc probe LAST (draw bars / screencap diag; survives on persist) =====
HWC=/mnt/vendor/persist/hwc
if [ -x $HWC/hwc_probe.sh ]; then
  log "hwc: start"
  sh $HWC/hwc_probe.sh
  log "hwc: done"
fi
log "done"
