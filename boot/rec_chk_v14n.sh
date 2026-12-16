#!/system/bin/sh
umount /mnt/vendor/persist 2>/dev/null
mkdir -p /mnt/vendor/persist
mount -t ext4 -o ro /dev/block/sda2 /mnt/vendor/persist 2>&1
df -h /mnt/vendor/persist | tail -1
ls -lt /mnt/vendor/persist/hwc/ | head -12
ls -l /mnt/vendor/persist/h/