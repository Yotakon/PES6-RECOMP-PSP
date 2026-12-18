#!/bin/bash
# Build build/android/pes6port.apk: the native library with the NDK, then a
# NativeActivity APK packaged by hand (aapt2 + zipalign + apksigner; no Gradle).
# The only Java is runtime/android/java (javac + d8 -> classes.dex). Needs the
# Android SDK build-tools, a platform, the NDK and a JDK.
#   tools/android_build.sh            build
#   tools/android_build.sh install    build, install on the connected device and push the game data
#                                     (several devices: ANDROID_SERIAL=<id> tools/android_build.sh install)
#   tools/android_build.sh mods [install]
#                                     the APK carries the preinstalled patches, mods/<id> for each
#                                     id in $PATCHES (default pech2026; docs/38 §7), the commentary
#                                     catalogues (mods/catalogues: clip numbers only, for the bank the
#                                     player adds), the replacement music in mods/music (docs/11 §8)
#                                     and the menu background, never the game data (pushed as above)
#                                     nor a PS2 commentary bank: the APK that can be shared.
#                                     PRODUCT=<id>: the app plays only that patch (the old docs/29)
#                                     PES6_LOBBY_SERVER=host:port: the online lobby built in (docs/41)
#   tools/android_build.sh bundle [install]
#                                     the same, but the APK carries the game data (assets/EBOOT.elf,
#                                     assets/pes6.iso stored uncompressed, ~1.3 GB) and the game
#                                     versions in mods/ (docs/17): nothing to push.
#                                     For the user's own device only -- never distribute it.
#   tools/android_build.sh iso [install]
#                                     like mods, as its own app (com.pes6port.iso,
#                                     build/android/pes6port-iso.apk, beside the others): the
#                                     player picks his ISO in the menu and the app decrypts its
#                                     EBOOT (docs/35). Carries pspdecrypt: GPL-3.
#   VERSION=1.0 tools/android_build.sh iso release
#                                     the APK published on GitHub Releases (docs/35 §Publicar):
#                                     signed with the release key, not the debug one, so updates
#                                     install over it -- $PES6_KEYSTORE (default
#                                     ~/.android/pes6-release.jks, password in <keystore>.pass),
#                                     never in the repo. Out: build/android/PES6-<VERSION>.apk.
set -euo pipefail
# Which line failed, when it is the CI that runs this (the runner only shows the last lines).
trap 'echo "android_build: fallo en la línea $LINENO: $BASH_COMMAND" >&2' ERR
BUNDLE=0; INSTALL=0; MODS=0; ISO=0; RELEASE=0
for a in "$@"; do case "$a" in bundle) BUNDLE=1; MODS=1;; mods) MODS=1;; iso) ISO=1; MODS=1;; install) INSTALL=1;; release) RELEASE=1;; esac; done
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# Version: VERSION env, else the VERSION file (1.0.0; 1.0.1 for small changes, 1.2.0 for big ones, 2.0.0 for huge ones).
VERSION="${VERSION:-$(tr -d ' \n' < "$ROOT/VERSION")}"
[[ "$VERSION" =~ ^([0-9]+)\.([0-9]+)(\.([0-9]+))?(-beta)?$ ]] || { echo "VERSION=<major>.<minor>[.<patch>][-beta]"; exit 1; }
VERSION_CODE=$(( BASH_REMATCH[1] * 10000 + BASH_REMATCH[2] * 100 + ${BASH_REMATCH[4]:-0} ))
if [ "$RELEASE" = 1 ]; then
    [ "$ISO" = 1 ] || { echo "release: only the iso APK is published"; exit 1; }
    RKS="${PES6_KEYSTORE:-$HOME/.android/pes6-release.jks}"
    [ -f "$RKS" ] && [ -f "$RKS.pass" ] || { echo "release: no key at $RKS (+ $RKS.pass)"; exit 1; }
fi
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# Termux / the phone itself: no SDK and no NDK, but Termux's clang with ndk-sysroot and
# ndk-multilib, plus aapt2/d8/apksigner/openjdk. The same script then compiles libpes6*.so
# for aarch64-linux-android26 with tools/android-termux.cmake and packages the APK by hand
# (tools/apk_add.py instead of zip, no zipalign: extractNativeLibs=true).
TERMUX=0
if [ -x "${PREFIX:-}/bin/aarch64-linux-android-clang" ] && [ -z "${ANDROID_NDK_HOME:-}" ] &&
   [ ! -d "${ANDROID_HOME:-/nonexistent}/ndk" ]; then
    TERMUX=1
fi
if [ "$TERMUX" = 1 ]; then
    SDK="${PREFIX}"
    NDK=""
    BT="$PREFIX/bin"
    JAR="${ANDROID_JAR:-$HOME/android-platform/android-34/android.jar}"
    [ -f "$JAR" ] || { echo "Termux: no android.jar (set ANDROID_JAR)"; exit 1; }
    PLATFORM="$(dirname "$JAR")"
    ADB="$PREFIX/bin/adb"
    TOOLCHAIN="$ROOT/tools/android-termux.cmake"
else
    SDK="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
    NDK="${ANDROID_NDK_HOME:-$( (ls -d "$SDK"/ndk/*/ /opt/homebrew/share/android-commandlinetools/ndk/*/ 2>/dev/null || true) | sort | tail -1)}"
    NDK="${NDK%/}"
    BT="$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)"
    PLATFORM="$(ls -d "$SDK"/platforms/android-3[4-9]* | sort -V | head -1)"
    JAR="$PLATFORM/android.jar"
    ADB="$SDK/platform-tools/adb"
    TOOLCHAIN="$NDK/build/cmake/android.toolchain.cmake"
fi
# Into the APK: zip is not in Termux; apk_add.py replaces entries in place.
apk_add() { python3 "$ROOT/tools/apk_add.py" "$@"; }
OUT="$ROOT/build/android"
ABI=${ABI:-arm64-v8a}   # x86_64 para emulador (CI)
PKG=com.pes6port
APK=pes6port.apk
[ "$ISO" = 1 ] && { PKG=com.pes6port.iso; APK=pes6port-iso.apk; }
PRODUCT=${PRODUCT-}               # a patch the app plays alone (product.h); empty: every patch (docs/38)
PATCHES=${PATCHES-}              # the patches the APK brings preinstalled (docs/38 §7)
if [ "$TERMUX" = 0 ]; then
    [ -d "$NDK" ] || { echo "Android NDK not found (set ANDROID_NDK_HOME)"; exit 1; }
    echo "NDK: $NDK"
else
    echo "Termux: clang aarch64-linux-android26 + ndk-sysroot/ndk-multilib"
fi
echo "build-tools: $BT"; echo "platform: $PLATFORM"
# The EBOOT the generated code comes from: a decrypted ISO must give exactly it (docs/35).
eboot_defs() {
    [ -f "$ROOT/build/EBOOT.elf" ] || { echo "-DPES6_EBOOT_SIZE=0 -DPES6_EBOOT_FNV=0"; return; }
    python3 - "$ROOT/build/EBOOT.elf" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
h = 1469598103934665603
for b in d:
    h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
print('-DPES6_EBOOT_SIZE=%d -DPES6_EBOOT_FNV=0x%016xull' % (len(d), h))
PY
}

TERMUX_CMAKE=()
[ "$TERMUX" = 1 ] && TERMUX_CMAKE=(-DCMAKE_SYSTEM_NAME=Linux)
cmake -S "$ROOT/runtime/android" -B "$ROOT/runtime/android/build" \
      -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" "${TERMUX_CMAKE[@]}" \
      -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release \
      -DPES6_APP_VERSION="$VERSION" -DPES6_PRODUCT_VERSION="$PRODUCT" -DPES6_LOBBY_SERVER="${PES6_LOBBY_SERVER:-}" -DPES6_VULKAN="$([ -n "${VULKAN:-}" ] && echo ON || echo OFF)" $(eboot_defs) > "$OUT.cmake.log" 2>&1 \
  || { mkdir -p "$OUT"; tail -20 "$OUT.cmake.log"; exit 1; }
cmake --build "$ROOT/runtime/android/build" -j"${JOBS:-3}"
# The lobby server must really be in the library (a wrong source path once left it out silently).
if [ -n "${PES6_LOBBY_SERVER:-}" ] && ! strings -a "$ROOT/runtime/android/build/libpes6_gl.so" | grep -xF "$PES6_LOBBY_SERVER" >/dev/null; then
    echo "PES6_LOBBY_SERVER=$PES6_LOBBY_SERVER is not in libpes6_gl.so"; exit 1
fi

# the work files go; the APKs already built stay (bundle, mods and iso live side by side)
mkdir -p "$OUT"; find "$OUT" -mindepth 1 -maxdepth 1 ! -name '*.apk' -exec rm -rf {} +
mkdir -p "$OUT/pkg/lib/$ABI"
# libpes6.so picks the engine (loader.c); libpes6_gl.so / libpes6_vk.so are the game itself
for lib in libpes6.so libpes6_gl.so libpes6_vk.so; do
    [ -f "$ROOT/runtime/android/build/$lib" ] || continue
    if [ "$TERMUX" = 1 ]; then STRIP=llvm-strip; else STRIP=$("$NDK/toolchains/llvm/prebuilt/"*/bin/llvm-strip -h >/dev/null 2>&1 && echo "$NDK/toolchains/llvm/prebuilt/"*/bin/llvm-strip); fi
    "$STRIP" -o "$OUT/pkg/lib/$ABI/$lib" "$ROOT/runtime/android/build/$lib"
done
# Simbolos de la libreria del juego sin recortar: el log de un cierre trae direcciones (pes6_anterior.log) y
# con este mapa se ve en que funcion estaban. Va como archivo aparte, no dentro del APK.
NM=$(ls "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-nm 2>/dev/null | head -1 || true)
[ -n "$NM" ] || NM=$(command -v llvm-nm || true)
if [ -n "$NM" ] && [ -f "$ROOT/runtime/android/build/libpes6_vk.so" ]; then
    "$NM" -n --defined-only "$ROOT/runtime/android/build/libpes6_vk.so" 2>/dev/null | gzip -9 > "$OUT/simbolos-libpes6_vk.txt.gz" || true
fi
# Launcher icon (tools/app_icon.py): from the user's logo in mods/app_icon/ when there is
# one (not versioned), else a plain one.
ICON_SRC=$(ls "$ROOT"/assets/app_icon/icon.* "$ROOT"/mods/app_icon/icon.* 2>/dev/null | head -1 || true)
if [ -d "$ROOT/assets/app_icon_res" ]; then rm -rf "$OUT/res"; mkdir -p "$OUT/res"; cp -R "$ROOT/assets/app_icon_res/." "$OUT/res/"   # the icon of the project's other app (adaptive, PES 6 PSP RECOMP)
else python3 "$ROOT/tools/app_icon.py" ${ICON_SRC:+"$ICON_SRC"} "$OUT/res"; fi
cp -R "$ROOT/runtime/android/res/." "$OUT/res/"     # the theme (values*/styles.xml): screen cutout
"$BT/aapt2" compile --dir "$OUT/res" -o "$OUT/res.zip"
"$BT/aapt2" link -o "$OUT/base.apk" -I "$JAR" \
    --manifest "$ROOT/runtime/android/AndroidManifest.xml" "$OUT/res.zip" \
    $( [ "$ISO" = 1 ] && echo --rename-manifest-package "$PKG" ) \
    --version-name "$VERSION" --version-code "$VERSION_CODE" --replace-version
apk_add "$OUT/base.apk" lib "$OUT/pkg/lib"
# Java helpers (Wi-Fi Direct): classes.dex at the APK root.
mkdir -p "$OUT/classes" "$OUT/dex"
javac --release 8 -cp "$JAR" -d "$OUT/classes" $(find "$ROOT/runtime/android/java" -name '*.java')
"$BT/d8" --release --min-api 26 --lib "$JAR" --output "$OUT/dex" $(find "$OUT/classes" -name '*.class')
apk_add "$OUT/base.apk" classes.dex "$OUT/dex/classes.dex"
if [ "$BUNDLE" = 1 ]; then
    # -0: stored, so the host reads the ISO in place (AAsset_openFileDescriptor64).
    mkdir -p "$OUT/pkg/assets"
    ln -f "$ROOT/build/EBOOT.elf" "$OUT/pkg/assets/EBOOT.elf"
    ln -f "$ROOT/data/pes6.iso" "$OUT/pkg/assets/pes6.iso"
    apk_add "$OUT/base.apk" assets/EBOOT.elf "$OUT/pkg/assets/EBOOT.elf" --stored
    apk_add "$OUT/base.apk" assets/pes6.iso "$OUT/pkg/assets/pes6.iso" --stored
fi
if [ "$MODS" = 1 ]; then
    # What goes in, as paths under mods/ (one per line), then linked into assets/mods/ with
    # assets/mods/index.txt ("<path> <size> <sha1>"), from which the app copies them into its
    # files directory on start.
    LIST="$OUT/mods_list.txt"; : > "$LIST"
    [ -d "$ROOT/mods" ] || mkdir -p "$ROOT/mods"      # a fresh checkout has no mods/ (CI): nothing to preinstall
    # Preinstalled patches (docs/38 §7): mods/<id>/ for each id in PATCHES (and PRODUCT) -- mod.json or
    # version.txt, textures/, afs/, faces/, commentary/, save/ and uni/ (the kits, docs/45: map.txt +
    # the kit folders; not the .orig pristine copies, the .base copy of tools/roster_update.py, nor
    # source images). The player can delete them.
    for id in $PATCHES $PRODUCT; do
        [ -f "$ROOT/mods/$id/mod.json" ] || [ -f "$ROOT/mods/$id/version.txt" ] || { echo "no patch mods/$id"; exit 1; }
        (cd "$ROOT/mods" && find "$id/mod.json" "$id/version.txt" "$id/textures" "$id/afs" "$id/faces" "$id/commentary" "$id/save" "$id/uni" "$id/logos" -type f ! -name '*.orig' ! -name '*.base' 2>/dev/null || true) >> "$LIST"   # a missing mod.json or version.txt is fine
    done
    sort -u -o "$LIST" "$LIST"
    # Textures for every version (mods/common/textures: the menu background, tools/menu_background.py).
    (cd "$ROOT/mods" && find common/textures -type f -name '*.pam' 2>/dev/null || true) >> "$LIST"
    # Replacement music (tools/music_replace.py, docs/11 §8): mods/music/track*.pcm, for every version.
    (cd "$ROOT/mods" && find music -maxdepth 1 -type f -name 'track*.pcm' 2>/dev/null || true) >> "$LIST"
    # Commentary (docs/24, docs/38 §5): only the catalogues, mods/catalogues/<bank>.txt (clip numbers,
    # from tools/commentary/build_catalogue.py). The PS2 bank itself is the player's: imported in the
    # menu's Patches page. No APK carries one (7/11, decision of the user). e_sound.lengths: the English
    # bank's 13127 clip sizes (numbers, no sound), to place a bank in another language (docs/40).
    (cd "$ROOT/mods" && find catalogues -maxdepth 1 -type f \( -name '*.txt' -o -name '*.lengths' \) 2>/dev/null || true) >> "$LIST"
    if grep -E '\.afs$' "$LIST" | grep -vE '^[^/]+/(commentary|afs)/' | grep -q .; then
        echo "a PS2 commentary bank outside a patch would go into the APK:"; grep -E '\.afs$' "$LIST" | grep -vE '^[^/]+/(commentary|afs)/'; exit 1
    fi
    python3 - "$ROOT/mods" "$OUT/pkg/assets/mods" "$LIST" <<'PY'
import hashlib, os, sys
src, dst, lst = sys.argv[1:]
os.makedirs(dst, exist_ok=True)
with open(os.path.join(dst, 'index.txt'), 'w') as ix:
    for rel in filter(None, open(lst).read().split('\n')):
        a, b = os.path.join(src, rel), os.path.join(dst, rel)
        os.makedirs(os.path.dirname(b), exist_ok=True)
        os.link(a, b)
        h = hashlib.sha1()
        with open(a, 'rb') as f:
            for chunk in iter(lambda: f.read(1 << 20), b''):
                h.update(chunk)
        ix.write('%s %d %s\n' % (rel, os.path.getsize(a), h.hexdigest()))
PY
    [ -s "$OUT/pkg/assets/mods/index.txt" ] && apk_add "$OUT/base.apk" assets/mods "$OUT/pkg/assets/mods"
fi
if [ "$TERMUX" = 1 ]; then
    # No zipalign in Termux: extractNativeLibs=true extracts the libraries, so alignment is not needed.
    mv "$OUT/base.apk" "$OUT/aligned.apk"
else
    "$BT/zipalign" -f -p 4 "$OUT/base.apk" "$OUT/aligned.apk"; rm -f "$OUT/base.apk"   # disk: one copy at a time
fi
KS="$ROOT/build/android-debug.keystore"
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias debug \
    -dname "CN=PES6PORT debug" -keyalg RSA -keysize 2048 -validity 10000 > /dev/null 2>&1
if [ "$RELEASE" = 1 ]; then
    APK="PES6-Recomp-$VERSION.apk"
    "$BT/apksigner" sign --ks "$RKS" --ks-pass "file:$RKS.pass" \
        --out "$OUT/$APK" "$OUT/aligned.apk"
elif [ -n "${SIGN_KS:-}" ]; then
    # CI: the release key from the ANDROID_KEY secret (SIGN_KS, SIGN_ALIAS, SIGN_PASS in the environment),
    # so every build installs over the last one. Any package mode.
    "$BT/apksigner" sign --ks "$SIGN_KS" --ks-key-alias "$SIGN_ALIAS" --ks-pass env:SIGN_PASS --key-pass env:SIGN_PASS \
        --out "$OUT/$APK" "$OUT/aligned.apk"
else
    "$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
        --out "$OUT/$APK" "$OUT/aligned.apk"
fi
rm -f "$OUT/base.apk" "$OUT/aligned.apk"
rm -rf "$OUT/pkg/assets" 2>/dev/null || rm -rf "$OUT/pkg/assets" || true   # Finder may write a .DS_Store meanwhile
ls -lh "$OUT/$APK"
# A firm rule (docs/29): an APK to share never carries the game. Only bundle may, for the user's own phone.
if [ "$BUNDLE" = 0 ] && unzip -l "$OUT/$APK" | grep -Eiq '\.(iso|cso|elf|prx|pbp)$|EBOOT'; then
    echo "error: $APK carries game data:"; unzip -l "$OUT/$APK" | grep -Ei '\.(iso|cso|elf|prx|pbp)$|EBOOT' | head
    rm -f "$OUT/$APK"; exit 1
fi

if [ "$INSTALL" = 1 ] && [ "$BUNDLE" = 1 ]; then
    "$ADB" install -r --no-incremental "$OUT/$APK"
    echo "installed (game data inside the APK)."
elif [ "$INSTALL" = 1 ] && [ "$ISO" = 1 ]; then
    "$ADB" install -r "$OUT/$APK"
    echo "installed: open it and choose the ISO in the menu."
elif [ "$INSTALL" = 1 ]; then
    "$ADB" install -r "$OUT/$APK"
    DIR=/sdcard/Android/data/$PKG/files
    "$ADB" shell mkdir -p "$DIR"
    # The game data is the user's own copy; it is pushed, never packaged.
    for f in "$ROOT/build/EBOOT.elf:EBOOT.elf" "$ROOT/data/pes6.iso:pes6.iso"; do
        src="${f%%:*}"; dst="$DIR/${f##*:}"
        have="$( ("$ADB" shell "stat -c %s $dst 2>/dev/null" || true) | tr -d '\r')"
        [ "$have" = "$(stat -f %z "$src")" ] || "$ADB" push "$src" "$dst"
    done
    echo "installed. start with: $ADB shell am start -n $PKG/android.app.NativeActivity"
fi
