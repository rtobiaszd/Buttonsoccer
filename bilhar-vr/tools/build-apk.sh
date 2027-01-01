#!/bin/bash
# Build do Bilhar VR sem Gradle: clang do NDK + aapt2 + zipalign + apksigner.
# Reaproveita loader OpenXR e chave de prototipo do projeto pai (../),
# sem versionar binarios nem segredos. Sem custos nem licencas.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PARENT="$(cd "$ROOT/.." && pwd)"
SDK="${ANDROID_HOME:-$HOME/workspace/android-sdk}"
NDK="$SDK/ndk/23.1.7779620"
BIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
SYS="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot"
BT="$SDK/build-tools/34.0.0"
export JAVA_HOME="${JAVA_HOME:-$HOME/workspace/jdk17}"
export PATH="$JAVA_HOME/bin:$PATH"
cd "$ROOT"
# Modelos 3D CC0 versionados em base64 (models-src/*.mesh.b64);
# decodifica para os assets se faltar (ver CREDITS.md).
mkdir -p app/src/main/assets/models
for b64 in models-src/*.mesh.b64; do
  [ -e "$b64" ] || continue
  mesh="app/src/main/assets/models/$(basename "${b64%.b64}")"
  [ -f "$mesh" ] || base64 -d "$b64" > "$mesh"
done
mkdir -p build/lib/arm64-v8a build/obj

# Loader OpenXR (binario oficial do Khronos, nao versionado): usa o do pai
# ou baixa do Maven Central se faltar.
LOADER="$PARENT/third_party/openxr/lib/arm64-v8a/libopenxr_loader.so"
if [ ! -f "$LOADER" ]; then
  echo "Baixando loader OpenXR 1.1.54 do Maven Central..."
  mkdir -p "$PARENT/third_party/openxr/lib/arm64-v8a" build/loader
  curl -sL -o build/loader/loader.aar \
    https://repo1.maven.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.54/openxr_loader_for_android-1.1.54.aar
  (cd build/loader && unzip -o -q loader.aar 'jni/arm64-v8a/libopenxr_loader.so')
  cp build/loader/jni/arm64-v8a/libopenxr_loader.so "$LOADER"
fi

# 1. Codigo nativo (clang-12 direto, como no projeto pai).
"$BIN/clang-12" --target=aarch64-linux-android29 --sysroot="$SYS" \
  -std=c++17 -O2 -fPIC -Wall -Wextra -Wno-unused-parameter \
  -Wno-missing-field-initializers -fno-exceptions -fno-rtti \
  -I "$PARENT/third_party/openxr/include" -I "$NDK/sources/android/native_app_glue" \
  -c app/src/main/cpp/main.cpp -o build/obj/main.o
"$BIN/clang-12" --target=aarch64-linux-android29 --sysroot="$SYS" \
  -O2 -fPIC -c "$NDK/sources/android/native_app_glue/android_native_app_glue.c" \
  -o build/obj/glue.o
"$BIN/clang-12" --target=aarch64-linux-android29 --sysroot="$SYS" \
  -shared build/obj/main.o build/obj/glue.o \
  -L "$PARENT/third_party/openxr/lib/arm64-v8a" -lopenxr_loader \
  "$SYS/usr/lib/aarch64-linux-android/libc++_static.a" \
  "$SYS/usr/lib/aarch64-linux-android/libc++abi.a" \
  -landroid -llog -laaudio -lEGL -lGLESv3 -lm -ldl \
  -o build/lib/arm64-v8a/libmain.so
"$BIN/llvm-objcopy" --strip-all build/lib/arm64-v8a/libmain.so
cp "$LOADER" build/lib/arm64-v8a/

# 2. Manifesto -> APK base
"$BT/aapt2" link -o build/base.apk \
  -I "$SDK/platforms/android-34/android.jar" \
  --manifest app/src/main/AndroidManifest.xml \
  -A app/src/main/assets \
  --min-sdk-version 29 --target-sdk-version 34

# 3. Bibliotecas nativas
cp build/base.apk build/unsigned.apk
(cd build && zip -q -0 -r unsigned.apk lib)
"$BT/zipalign" -f -p 4 build/unsigned.apk build/aligned.apk

# 4. Assinatura com a mesma chave de prototipo do futebol de botao
#    (signing/ do pai, fora do repositorio; senha nunca exposta).
if [ ! -f "$PARENT/signing/prototype.keystore" ]; then
  echo "Chave de prototipo nao encontrada em ../signing — rode o build do pai antes." >&2
  exit 1
fi
"$BT/apksigner" sign --ks "$PARENT/signing/prototype.keystore" \
  --ks-pass "pass:$(cat "$PARENT/signing/password.txt")" \
  --key-pass "pass:$(cat "$PARENT/signing/password.txt")" \
  --out bilhar-vr.apk build/aligned.apk
"$BT/apksigner" verify --verbose bilhar-vr.apk | head -5
ls -la bilhar-vr.apk
