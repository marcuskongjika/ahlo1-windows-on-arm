# The app's script on fake partitions. Usage: bash test.sh <recovery_a.img> <uefi.img>
D=$(cd "$(dirname "$0")/.."; pwd); REC=$(realpath "$1"); IMG=$(realpath "$2"); T=$(mktemp -d); mkdir -p $T/bin; cd $T
tr -d '\r' < $D/assets/win.sh > win.sh; cp "$REC" real; cp "$IMG" img; truncate -s 104857600 zero; H=$(sha256sum img | cut -c1-64)
printf '#!/bin/sh\necho ${SLOT:-_a}\n' > bin/getprop; printf '#!/bin/sh\necho "SETPROP $*"\n' > bin/setprop; chmod +x bin/*; export PATH=$T/bin:$PATH AHLO_TEST=1 AHLO_A=$T/a AHLO_B=$T/b
SH=${SH:-sh}; n=0; bad=0
t(){ n=$((n+1)); if eval "$2"; then echo "ok   $1"; else bad=1; echo "FAIL $1"; echo "$O"; fi; }
run(){ O=$($SH win.sh "$@" 2>&1); R=$?; }
cp real a; cp zero b
run check; t "check writes nothing" '[ $R = 0 ] && cmp -s a real && cmp -s b zero && echo "$O" | grep -q "recovery_a: recovery, recovery_b: empty"'
run go img $H; t "first time: spare copy made, UEFI in place, reboot" '[ $R = 0 ] && cmp -s b real && cmp -s -n $(stat -c %s img) a img && echo "$O" | grep -q "SETPROP sys.powerctl reboot,recovery"'
run go img $H; t "again while borrowed: spare copy kept" '[ $R = 0 ] && cmp -s b real'
run restore; t "restore gives the original" '[ $R = 0 ] && cmp -s a real'
run go img $(echo $H | tr 0-9 1-90); t "damaged image refused, nothing written" '[ $R = 1 ] && cmp -s a real && ! echo "$O" | grep -q SETPROP'
SLOT=_b; export SLOT; run go img $H; t "slot B refused" '[ $R = 1 ] && cmp -s a real'; unset SLOT
cp img a; truncate -s 104857600 a; cp zero b; run go img $H; t "no recovery anywhere: refused" '[ $R = 1 ] && cmp -s b zero'
cp real a; head -c 104857600 /dev/zero | tr '\0' x > b; run go img $H; t "unknown data in recovery_b: refused, kept" '[ $R = 1 ] && cmp -s a real && [ "$(head -c1 b)" = x ]'
cp zero a; cp real b; run go img $H; t "empty recovery_a: refused" '[ $R = 1 ] && cmp -s a zero'
cp real a; truncate -s 1000 b; run go img $H; t "wrong size refused" '[ $R = 1 ] && cmp -s a real'
echo "$n tests, bad=$bad"
