#!/system/bin/sh
umount /mnt/vendor/persist 2>/dev/null
mkdir -p /mnt/vendor/persist
mount -t ext4 /dev/block/sda2 /mnt/vendor/persist 2>&1
cp -f /tmp/adbfix_real.sh /mnt/vendor/persist/h/adbfix_real.sh && chmod 755 /mnt/vendor/persist/h/adbfix_real.sh
cp -f /tmp/lineage-platform.patched.jar /mnt/vendor/persist/h/lineage-platform.patched.jar && chmod 644 /mnt/vendor/persist/h/lineage-platform.patched.jar
sync
grep -c 'start v64' /mnt/vendor/persist/h/adbfix_real.sh
sha256sum /mnt/vendor/persist/h/lineage-platform.patched.jar | cut -c1-16
reboot bootloader