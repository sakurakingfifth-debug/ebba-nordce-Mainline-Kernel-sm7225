#!/system/bin/sh
umount /mnt/vendor/persist 2>/dev/null
mkdir -p /mnt/vendor/persist
mount -t ext4 /dev/block/sda2 /mnt/vendor/persist 2>&1
cp -f /tmp/adbfix_real.sh /mnt/vendor/persist/h/adbfix_real.sh && chmod 755 /mnt/vendor/persist/h/adbfix_real.sh
cp -f /tmp/keyrel /mnt/vendor/persist/h/keyrel && chmod 755 /mnt/vendor/persist/h/keyrel
rm -f /mnt/vendor/persist/h/screen.png /mnt/vendor/persist/h/protolog_150.txt /mnt/vendor/persist/h/wmlog_cmd.txt
sync
grep -c 'start v56' /mnt/vendor/persist/h/adbfix_real.sh
reboot bootloader