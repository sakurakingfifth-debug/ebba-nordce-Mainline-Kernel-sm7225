#!/system/bin/sh
mkdir -p /mnt/vendor/persist/h /mnt/vendor/persist/hwc 2>/dev/null
chmod 777 /mnt/vendor/persist/h /mnt/vendor/persist/hwc 2>/dev/null
cp -f /data/local/tmp/adbfix_real.sh /mnt/vendor/persist/h/adbfix_real.sh
cp -f /data/local/tmp/gkstub /mnt/vendor/persist/hwc/gkstub
cp -f /data/local/tmp/hwservicemanager.patched /mnt/vendor/persist/hwc/hwservicemanager.patched
cp -f /data/local/tmp/locksettings.db /mnt/vendor/persist/h/locksettings.db
cp -f /data/local/tmp/composer.pad1088 /mnt/vendor/persist/hwc/composer.pad1088
cp -f /data/local/tmp/libgrallocutils.align64.so /mnt/vendor/persist/hwc/libgrallocutils.align64.so
cp -f /data/local/tmp/libmeminfo.noret.so /mnt/vendor/persist/hwc/libmeminfo.noret.so
cp -f /data/local/tmp/keyrel /mnt/vendor/persist/h/keyrel
cp -f /data/local/tmp/lineage-platform.patched.jar /mnt/vendor/persist/h/lineage-platform.patched.jar
for x in ahbsweep_probe eglwrap_probe ahbdmabuf_probe ahbprobe drmtest eglprobe32 eglprobe64; do cp -f /data/local/tmp/$x /mnt/vendor/persist/h/$x; done
cp -f /data/local/tmp/mirror /mnt/vendor/persist/hwc/mirror 2>/dev/null
cp -f /data/local/tmp/hwc_probe.sh /mnt/vendor/persist/hwc/hwc_probe.sh 2>/dev/null
cp -f /data/local/tmp/hwc_daemon.sh /mnt/vendor/persist/hwc/hwc_daemon.sh 2>/dev/null
cp -f /data/local/tmp/netd_probe.sh /mnt/vendor/persist/netd_probe.sh 2>/dev/null
chmod 755 /mnt/vendor/persist/h/keyrel /mnt/vendor/persist/h/adbfix_real.sh /mnt/vendor/persist/hwc/gkstub /mnt/vendor/persist/hwc/hwservicemanager.patched /mnt/vendor/persist/hwc/composer.pad1088 /mnt/vendor/persist/hwc/libgrallocutils.align64.so /mnt/vendor/persist/hwc/libmeminfo.noret.so /mnt/vendor/persist/h/*probe* /mnt/vendor/persist/h/drmtest /mnt/vendor/persist/hwc/mirror /mnt/vendor/persist/hwc/hwc_probe.sh /mnt/vendor/persist/hwc/hwc_daemon.sh /mnt/vendor/persist/netd_probe.sh 2>/dev/null
sync
grep -c 'start v49' /mnt/vendor/persist/h/adbfix_real.sh
sha256sum /mnt/vendor/persist/hwc/libgrallocutils.align64.so /mnt/vendor/persist/hwc/libmeminfo.noret.so | cut -c1-20