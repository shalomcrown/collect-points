#!/bin/bash
set -euo pipefail
# Build OpenSSL ${ANDROID_OPENSSL_VERSION} shared libraries for Android arm64.
# Output: $ANDROID_OPENSSL_PREFIX/arm64-v8a/{libssl_3.so,libcrypto_3.so}
# Idempotent: skips the build when the output already exists.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=prereqs.env
source "$ROOT/scripts/prereqs.env"

ANDROID_SDK_ROOT="${ANDROID_SDK_ROOT:-/opt/android-sdk}"
ANDROID_NDK_ROOT="$ANDROID_SDK_ROOT/ndk/$ANDROID_NDK_VERSION"
ABI_DIR="$ANDROID_OPENSSL_PREFIX/arm64-v8a"
READELF="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
TARBALL="openssl-${ANDROID_OPENSSL_VERSION}.tar.gz"
URL="https://github.com/openssl/openssl/releases/download/openssl-${ANDROID_OPENSSL_VERSION}/${TARBALL}"

if [ -f "$ABI_DIR/libssl_3.so" ] && [ -f "$ABI_DIR/libcrypto_3.so" ]; then
    echo "Android OpenSSL ${ANDROID_OPENSSL_VERSION} already present at $ABI_DIR"
    exit 0
fi
if [ ! -d "$ANDROID_NDK_ROOT" ]; then
    echo "Android NDK not found at $ANDROID_NDK_ROOT. Run ./install-prereqs.sh --mode android" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

curl -fsSL -o "$WORK/$TARBALL" "$URL"
echo "${ANDROID_OPENSSL_SHA256}  $WORK/$TARBALL" | sha256sum -c -
tar -xzf "$WORK/$TARBALL" -C "$WORK"

export PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
SRC="$WORK/openssl-${ANDROID_OPENSSL_VERSION}"
(
    cd "$SRC"
    # Qt 6's Android OpenSSL backend defaults ANDROID_OPENSSL_SUFFIX to "_3" and dlopens
    # libssl_3.so / libcrypto_3.so. shlib_variant gives both the _3 suffix while still
    # creating the build-time libcrypto.so symlink so libssl_3.so links dynamically to libcrypto_3.so.
    sed -i 's/shared_extension => "\.so",/shared_extension => ".so", shlib_variant => "_3",/' Configurations/15-android.conf
    ./Configure android-arm64 -D__ANDROID_API__=28 shared no-tests \
        --prefix="$WORK/install" --openssldir="$WORK/install/ssl" \
        "-Wl,-z,max-page-size=16384"
    make -j"$(nproc)" build_libs
)

mkdir -p "$ABI_DIR"
install -m 0644 "$SRC/libssl_3.so" "$SRC/libcrypto_3.so" "$ABI_DIR/"

if ! "$READELF" -d "$ABI_DIR/libssl_3.so" | grep -q 'Shared library: \[libcrypto_3\.so\]'; then
    echo "libssl_3.so does not dynamically link libcrypto_3.so" >&2
    exit 1
fi

for so in "$ABI_DIR/libssl_3.so" "$ABI_DIR/libcrypto_3.so"; do
    if ! "$READELF" -h "$so" | grep -q 'AArch64'; then
        echo "${so##*/} is not an arm64 library" >&2
        exit 1
    fi
    aligns="$("$READELF" -W -l "$so" | awk '$1=="LOAD" { print $NF }')"
    for align in $aligns; do
        if [ "$((align))" -lt "$((0x4000))" ]; then
            echo "${so##*/} has a LOAD segment aligned to $align, below 16 KB" >&2
            exit 1
        fi
    done
done

echo "Installed Android OpenSSL ${ANDROID_OPENSSL_VERSION} to $ABI_DIR"
