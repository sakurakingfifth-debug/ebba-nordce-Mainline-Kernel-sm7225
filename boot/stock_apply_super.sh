#!/system/bin/sh
echo "=== apply_all ==="
sh /data/local/tmp/apply_all.sh
echo "rc_all=$?"
echo "=== apply_prodwin ==="
sh /data/local/tmp/apply_prodwin.sh
echo "rc_prodwin=$?"