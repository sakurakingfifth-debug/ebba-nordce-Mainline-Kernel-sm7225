#!/system/bin/sh
echo "before: $(ls /mnt/vendor/persist | tr '\n' ' ')"
rm -rf /mnt/vendor/persist/gfx /mnt/vendor/persist/hwc /mnt/vendor/persist/h /mnt/vendor/persist/netd_probe.sh /mnt/vendor/persist/boot_actions.sh
sync
echo "after: $(ls /mnt/vendor/persist | tr '\n' ' ')"
df -h /mnt/vendor/persist | tail -1