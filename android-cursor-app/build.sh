#!/bin/bash
# 編譯 HID 光標 App（不用 Gradle，直接 SDK 工具）→ android-cursor-app/build/hid-cursor.apk
# 需要：JDK 17、Android SDK（platforms/android-34/android.jar + build-tools/34.0.0）。
# 路徑和 esp32-keymapper 的 android-app/build.sh 一樣用 ../.tools/android，或者用 ANDROID_SDK 覆蓋：
#   ANDROID_SDK=/c/Android/Sdk ./build.sh
set -eo pipefail
cd "$(dirname "$0")"
T="${ANDROID_SDK:-$(cd .. && pwd)/.tools/android}"
if [ -d "$T/build-tools/34.0.0" ]; then BT="$T/build-tools/34.0.0"; else BT="$T/bt/android-14"; fi
if [ -f "$T/platforms/android-34/android.jar" ]; then JAR="$T/platforms/android-34/android.jar"; else JAR="$T/platform/android-34/android.jar"; fi
if [ -z "$JAVA_HOME" ] && [ -d "$T/jdk/Contents/Home" ]; then export JAVA_HOME="$T/jdk/Contents/Home"; export PATH="$JAVA_HOME/bin:$PATH"; fi
KEY="$T/debug.keystore"
[ -f "$KEY" ] || keytool -genkeypair -keystore "$KEY" -storepass android -keypass android -alias key \
    -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Debug" 2>/dev/null
rm -rf build; mkdir -p build/gen build/classes
"$BT/aapt2" link -I "$JAR" --manifest AndroidManifest.xml --java build/gen -o build/base.apk
javac -nowarn -Xlint:-options -encoding UTF-8 -source 11 -target 11 -classpath "$JAR" -d build/classes \
    $(find src build/gen -name '*.java')
"$BT/d8" --min-api 26 --lib "$JAR" --output build $(find build/classes -name '*.class')
(cd build && zip -q base.apk classes.dex)
"$BT/zipalign" -f 4 build/base.apk build/aligned.apk
"$BT/apksigner" sign --ks "$KEY" --ks-pass pass:android --out build/hid-cursor.apk build/aligned.apk
"$BT/apksigner" verify build/hid-cursor.apk
ls -lh build/hid-cursor.apk
