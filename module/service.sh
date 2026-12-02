#!/system/bin/sh
MODDIR=${0%/*}
while [ "$(getprop sys.boot_completed)" != "1" ]; do
  sleep 2
done
killall echo_btn_daemon 2>/dev/null
/system/bin/echo_btn_daemon "$MODDIR/echo_btn.conf" >/dev/null 2>&1 &
