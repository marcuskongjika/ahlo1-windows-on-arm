#!/bin/bash
# Builds RebootToWindows.apk with the Android SDK and a JDK, without Gradle. Put the UEFI image in assets/uefi.img first
set -e; cd "$(dirname "$0")"; SDK=$(cygpath -m "${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}"); BT=$SDK/build-tools/36.0.0; J=$SDK/platforms/android-36/android.jar
rm -rf out; mkdir -p out/classes; $BT/aapt2.exe compile --dir res -o out/res.zip
$BT/aapt2.exe link -o out/base.apk -I $J --manifest AndroidManifest.xml -A assets out/res.zip
javac -nowarn --release 17 -cp $J -d out/classes src/org/ahlo/reboot/*.java
java -cp $BT/lib/d8.jar com.android.tools.r8.D8 --release --min-api 29 --lib $J --output out $(find out/classes -name '*.class')
python -I -c "import zipfile;z=zipfile.ZipFile('out/base.apk','a',zipfile.ZIP_DEFLATED);z.write('out/classes.dex','classes.dex')"
$BT/zipalign.exe -f 4 out/base.apk out/aligned.apk
[ -f key.jks ] || keytool -genkeypair -keystore key.jks -storepass ahloreboot -alias app -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Ahlo 1 reboot app" 2>/dev/null
java -jar $BT/lib/apksigner.jar sign --ks key.jks --ks-pass pass:ahloreboot --out RebootToWindows.apk out/aligned.apk
java -jar $BT/lib/apksigner.jar verify --print-certs RebootToWindows.apk | head -1; $BT/aapt2.exe dump badging RebootToWindows.apk | grep -E "^package|launchable|uses-permission" || true; ls -l RebootToWindows.apk
