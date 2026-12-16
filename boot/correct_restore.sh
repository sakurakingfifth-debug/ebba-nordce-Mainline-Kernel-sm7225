#!/system/bin/sh
SUPER=/dev/block/sda11
T=/tmp
echo "=== restore ORIGINAL windows to super ==="
dd if=$T/orig_block.bin of=$SUPER bs=4096 seek=822604 conv=notrunc 2>/dev/null
dd if=$T/ckwin_0.bin of=$SUPER bs=4096 seek=474503 conv=notrunc 2>/dev/null
dd if=$T/ckwin_1.bin of=$SUPER bs=4096 seek=474504 conv=notrunc 2>/dev/null
dd if=$T/voldwin_orig.bin of=$SUPER bs=4096 seek=473820 conv=notrunc 2>/dev/null
dd if=$T/kwin_orig.bin of=$SUPER bs=4096 seek=474509 conv=notrunc 2>/dev/null
dd if=$T/netdwin_0.bin of=$SUPER bs=4096 seek=474543 conv=notrunc 2>/dev/null
dd if=$T/netdwin_1.bin of=$SUPER bs=4096 seek=474544 conv=notrunc 2>/dev/null
dd if=$T/sfwin.bin of=$SUPER bs=4096 seek=474560 conv=notrunc 2>/dev/null
dd if=$T/prodwin_orig0.bin of=$SUPER bs=4096 seek=108002 conv=notrunc 2>/dev/null
dd if=$T/prodwin_orig1.bin of=$SUPER bs=4096 seek=1064306 conv=notrunc 2>/dev/null
sync
echo "=== verify readback md5 ==="
for spec in "822604 orig_block.bin" "474503 ckwin_0.bin" "474504 ckwin_1.bin" "473820 voldwin_orig.bin" "474509 kwin_orig.bin" "474543 netdwin_0.bin" "474544 netdwin_1.bin" "474560 sfwin.bin" "108002 prodwin_orig0.bin" "1064306 prodwin_orig1.bin"; do
  set -- $spec
  dd if=$SUPER of=$T/rb_$1.bin bs=4096 skip=$1 count=1 2>/dev/null
  a=$(md5sum $T/rb_$1.bin | cut -d' ' -f1)
  b=$(md5sum $T/$2 | cut -d' ' -f1)
  echo "$1 $a $b $( [ "$a" = "$b" ] && echo OK || echo MISMATCH )"
done
sync
echo CORRECT_RESTORE_DONE