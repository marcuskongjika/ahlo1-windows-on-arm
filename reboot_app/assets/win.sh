#!/system/bin/sh
# Ahlo 1: borrow the recovery partition to start the Windows UEFI. Needs root.
# win.sh check                 only looks, writes nothing
# win.sh go <image> <sha256>   spare copy of recovery (first time), UEFI into recovery_a, reboot
# win.sh restore               puts Android's recovery back from recovery_b
A=${AHLO_A:-/dev/block/by-name/recovery_a}
B=${AHLO_B:-/dev/block/by-name/recovery_b}
SIZE=104857600
MAX=16777216

stop() { echo "STOP: $1"; exit 1; }

# Magic, header version, kernel size and ramdisk size of a boot image
kind() {
  H=$(dd if="$1" bs=64 count=1 2>/dev/null | od -An -v -tx1 | tr -d ' \n')
  [ ${#H} = 128 ] || { echo unreadable; return; }
  case "$H" in
    414e44524f494421*) ;;
    *) case "$H" in *[!0]*) echo other;; *) echo empty;; esac; return;;
  esac
  K=$(echo "$H" | cut -c17-24); R=$(echo "$H" | cut -c25-32); V=$(echo "$H" | cut -c81-88)
  if [ "$V" = 01000000 ] && [ "$K" != 00000000 ]; then echo windows
  elif [ "$V" = 04000000 ] && [ "$K" = 00000000 ] && [ "$R" != 00000000 ]; then echo recovery
  else echo other; fi
}

forget() { sync; [ -n "$AHLO_TEST" ] || echo 3 > /proc/sys/vm/drop_caches; }

copy() { dd if="$1" of="$2" bs=1048576 conv=notrunc 2>/dev/null || return 1; forget; }

restore() { copy "$B" "$A" && cmp "$A" "$B" >/dev/null 2>&1; }

[ -n "$AHLO_TEST" ] || [ "$(id -u)" = 0 ] || stop "no root"
[ "$(getprop ro.boot.slot_suffix)" = _a ] || stop "not on slot A"
for P in "$A" "$B"; do
  [ -e "$P" ] || stop "$P is missing"
  if [ -n "$AHLO_TEST" ]; then S=$(stat -c %s "$P"); else S=$(blockdev --getsize64 "$P"); fi
  [ "$S" = $SIZE ] || stop "$P has the wrong size ($S)"
done
KA=$(kind "$A"); KB=$(kind "$B")
echo "recovery_a: $KA, recovery_b: $KB"

case "$1" in
  check)
    exit 0;;
  restore)
    [ "$KB" = recovery ] || stop "there is no spare copy"
    restore || stop "putting it back failed"
    echo "Android's recovery is back"; exit 0;;
  go) ;;
  *) stop "nothing to do";;
esac

IMG=$2
[ -f "$IMG" ] || stop "the UEFI image is missing"
N=$(stat -c %s "$IMG"); [ "$N" -gt 1048576 ] && [ "$N" -le $MAX ] || stop "the UEFI image has the wrong size"
[ "$(sha256sum "$IMG" | cut -c1-64)" = "$3" ] || stop "the UEFI image is damaged"
[ "$(kind "$IMG")" = windows ] || stop "this is not the Windows UEFI"

case "$KA" in
  recovery)
    if ! cmp "$A" "$B" >/dev/null 2>&1; then
      case "$KB" in empty|recovery) ;; *) stop "recovery_b holds something unknown";; esac
      echo "Making a spare copy of your recovery"
      copy "$A" "$B" && cmp "$A" "$B" >/dev/null 2>&1 || stop "the spare copy failed, recovery was not touched"
    fi;;
  windows)
    [ "$KB" = recovery ] || stop "Android's recovery is missing, put it back from the PC";;
  *) stop "recovery_a holds something unknown";;
esac

echo "Getting Windows ready"
if ! copy "$IMG" "$A" || [ "$(dd if="$A" bs=1048576 count=16 2>/dev/null | head -c "$N" | sha256sum | cut -c1-64)" != "$3" ]; then
  restore && stop "writing failed, your recovery was put back"
  stop "writing failed, and your recovery could not be put back. Use the PC"
fi
echo "Restarting into Windows"
sync
setprop sys.powerctl reboot,recovery
