#!/system/bin/sh
ls -l /tmp/mesa_libs2.tar.gz
dd if=/tmp/mesa_libs2.tar.gz of=/dev/block/sda7 bs=4096 conv=notrunc 2>&1 | tail -2
sync
echo "--- readback tar test ---"
dd if=/dev/block/sda7 of=/tmp/check.tgz bs=4096 count=18112 2>/dev/null
tar tzf /tmp/check.tgz 2>/dev/null | wc -l
rm -f /tmp/check.tgz /tmp/mesa_libs2.tar.gz
echo TAR_WRITTEN_SDA7
reboot bootloader