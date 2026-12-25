#!/usr/bin/env bash
# Builds the PocketNT Android app without Gradle: aapt2, javac, d8, apksigner.
# Packages build/android/pocketnt as lib/arm64-v8a/libpocketnt.so and pntgpu, which draws for it
# with Vulkan, as libpntgpu.so.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
BT="$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)"
PLATFORM="$(ls -d "$SDK"/platforms/android-* | sort -V | tail -1)"
ANDROID_JAR="$PLATFORM/android.jar"
if [[ -z "${JAVA_HOME:-}" && -d "/Applications/Android Studio.app/Contents/jbr/Contents/Home" ]]; then
  export JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
fi
JAVAC="${JAVA_HOME:+$JAVA_HOME/bin/}javac"

OUT="$ROOT/build-apk"
KERNEL="$ROOT/build/android/pocketnt"
"$ROOT/scripts/build_kernel.sh"

rm -rf "$OUT"
mkdir -p "$OUT/res" "$OUT/classes" "$OUT/dex" "$OUT/apk/lib/arm64-v8a"

"$BT/aapt2" compile --dir "$ROOT/app/res" -o "$OUT/res/compiled.zip"
"$BT/aapt2" link -o "$OUT/base.apk" -I "$ANDROID_JAR" \
  --manifest "$ROOT/app/AndroidManifest.xml" --java "$OUT/gen" \
  $([[ -n "${POCKETNT_RELEASE:-}" ]] || echo --debug-mode) \
  "$OUT/res/compiled.zip"

"$JAVAC" --release 17 -nowarn -classpath "$ANDROID_JAR" -d "$OUT/classes" \
  $(find "$ROOT/app/src" "$OUT/gen" -name '*.java')
"$BT/d8" --release --min-api 31 --lib "$ANDROID_JAR" --output "$OUT/dex" \
  $(find "$OUT/classes" -name '*.class')

cp "$KERNEL" "$OUT/apk/lib/arm64-v8a/libpocketnt.so"
cp "$ROOT/build/android/pntgpu" "$OUT/apk/lib/arm64-v8a/libpntgpu.so"
cp "$OUT/base.apk" "$OUT/unsigned.apk"
(cd "$OUT/dex" && zip -q -X "$OUT/unsigned.apk" classes.dex)
(cd "$OUT/apk" && zip -q -X -r "$OUT/unsigned.apk" lib)

"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
KS="${POCKETNT_KEYSTORE:-$HOME/.android/debug.keystore}"
"$BT/apksigner" sign --ks "$KS" --ks-pass "pass:${POCKETNT_KS_PASS:-android}" \
  --out "$OUT/PocketNT.apk" "$OUT/aligned.apk"
echo "[apk] $OUT/PocketNT.apk"
