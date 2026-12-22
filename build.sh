#!/bin/sh
# Builds out/hearing.apk with only a JDK (17+) and the Android SDK and NDK. No Gradle, no downloads.
set -e
cd "$(dirname "$0")"
stop() { echo "$1" >&2; exit 1; }
newest() { ls -d "$@" 2>/dev/null | sort -V | tail -1; }
command -v javac >/dev/null || stop "No Java found. Install a JDK, version 17 or newer."
S=${ANDROID_HOME:-$HOME/Library/Android/sdk}; [ -d "$S" ] || S=$HOME/Android/Sdk
[ -d "$S" ] || stop "Android SDK not found. Install Android Studio, or set ANDROID_HOME."
B=$(newest "$S"/build-tools/*); J=$(newest "$S"/platforms/android-*)/android.jar
CC=$(newest "$S"/ndk/*/toolchains/llvm/prebuilt/*/bin)/aarch64-linux-android30-clang++
[ -x "$B/aapt2" ] && [ -f "$J" ] || stop "Install 'Android SDK Build-Tools' and an 'Android SDK Platform' (35 or newer) in Android Studio > SDK Manager."
[ -x "$CC" ] || stop "Install 'NDK (Side by side)' in Android Studio > SDK Manager > SDK Tools."

W=out/work; rm -rf $W; mkdir -p $W/lib/arm64-v8a $W/cls $W/gen local
"$CC" -std=c++17 -O3 -ffast-math -fno-finite-math-only -Wall -shared -fPIC -static-libstdc++ -Wl,-s -Wl,-z,max-page-size=16384 \
  -o $W/lib/arm64-v8a/libhearing.so cpp/engine.cpp -laaudio -llog
"$B/aapt2" compile --dir res -o $W/res.zip
"$B/aapt2" link -I "$J" --manifest AndroidManifest.xml --java $W/gen -o $W/a.apk $W/res.zip
javac -encoding UTF-8 -nowarn --release 17 -cp "$J" -d $W/cls java/at/hearing/amp/*.java $W/gen/at/hearing/amp/R.java
"$B/d8" --release --min-api 30 --lib "$J" --output $W $(find $W/cls -name '*.class')
(cd $W && zip -q a.apk classes.dex && zip -q -0 a.apk lib/arm64-v8a/libhearing.so)
"$B/zipalign" -f -P 16 4 $W/a.apk $W/b.apk
# Your own signing key. Updates only install over an app signed with the same key, so keep local/.
K=local/debug.keystore
[ -f $K ] || keytool -genkeypair -keystore $K -storepass android -alias d -keyalg RSA -validity 10000 -dname CN=hearing 2>/dev/null
"$B/apksigner" sign --ks $K --ks-pass pass:android --out out/hearing.apk $W/b.apk
echo "Built out/hearing.apk"
