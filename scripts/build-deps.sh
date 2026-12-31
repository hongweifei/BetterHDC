#!/usr/bin/env bash
# Build libuv, OpenSSL, libusb, lz4, zlib and securec for a host build.
# Usage: bash scripts/build-deps.sh linux|windows
# Dependencies are written under third_party/deps/<platform>.
# Exit codes: 0 on success, non-zero on a fetch or build failure.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PLATFORM="${1:-linux}"
DEPS_ROOT="$ROOT/third_party/deps"
SRC_ROOT="$DEPS_ROOT/src"
PREFIX="$DEPS_ROOT/$PLATFORM"

mkdir -p "$SRC_ROOT" "$PREFIX"

fetch() {
    local url="$1" output="$2"
    [ -f "$output" ] || curl -fL --retry 3 --max-time 600 "$url" -o "$output"
}

extract_tar_gz() {
    local archive="$1" directory="$2"
    [ -d "$directory" ] || {
        mkdir -p "$directory"
        tar xzf "$archive" -C "$directory" --strip-components=1
    }
}

extract_tar_bz2() {
    local archive="$1" directory="$2"
    [ -d "$directory" ] || {
        mkdir -p "$directory"
        tar xjf "$archive" -C "$directory" --strip-components=1
    }
}

if [ "$PLATFORM" = "windows" ]; then
    CC="${CC:-x86_64-w64-mingw32-gcc}"
    CXX="${CXX:-x86_64-w64-mingw32-g++}"
    AR="${AR:-x86_64-w64-mingw32-ar}"
    CMAKE_ARGS=(
        -DCMAKE_SYSTEM_NAME=Windows
        -DCMAKE_C_COMPILER="$CC"
        -DCMAKE_CXX_COMPILER="$CXX"
        -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres
        -DCMAKE_INSTALL_PREFIX="$PREFIX"
    )
else
    CC="${CC:-cc}"
    CXX="${CXX:-c++}"
    AR="${AR:-ar}"
    CMAKE_ARGS=(-DCMAKE_INSTALL_PREFIX="$PREFIX")
fi

fetch https://codeload.github.com/libuv/libuv/tar.gz/refs/tags/v1.48.0 "$SRC_ROOT/libuv.tar.gz"
extract_tar_gz "$SRC_ROOT/libuv.tar.gz" "$SRC_ROOT/libuv-1.48.0"
cmake -S "$SRC_ROOT/libuv-1.48.0" -B "$SRC_ROOT/libuv-1.48.0/build" \
    "${CMAKE_ARGS[@]}" -DBUILD_SHARED_LIBS=OFF -DLIBUV_BUILD_TESTS=OFF -DLIBUV_BUILD_HEAVY=OFF
cmake --build "$SRC_ROOT/libuv-1.48.0/build" -j"$(nproc 2>/dev/null || echo 4)"
cmake --install "$SRC_ROOT/libuv-1.48.0/build"

fetch https://codeload.github.com/lz4/lz4/tar.gz/refs/tags/v1.9.4 "$SRC_ROOT/lz4.tar.gz"
extract_tar_gz "$SRC_ROOT/lz4.tar.gz" "$SRC_ROOT/lz4-1.9.4"
cmake -S "$SRC_ROOT/lz4-1.9.4/build/cmake" -B "$SRC_ROOT/lz4-1.9.4/build" \
    "${CMAKE_ARGS[@]}" -DBUILD_SHARED_LIBS=OFF -DLZ4_BUILD_CLI=OFF -DLZ4_BUILD_LEGACY_LZ4C=OFF
cmake --build "$SRC_ROOT/lz4-1.9.4/build" -j"$(nproc 2>/dev/null || echo 4)"
cmake --install "$SRC_ROOT/lz4-1.9.4/build"

fetch https://zlib.net/fossils/zlib-1.3.1.tar.gz "$SRC_ROOT/zlib.tar.gz"
extract_tar_gz "$SRC_ROOT/zlib.tar.gz" "$SRC_ROOT/zlib-1.3.1"
cmake -S "$SRC_ROOT/zlib-1.3.1" -B "$SRC_ROOT/zlib-1.3.1/build" \
    "${CMAKE_ARGS[@]}" -DZLIB_BUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build "$SRC_ROOT/zlib-1.3.1/build" -j"$(nproc 2>/dev/null || echo 4)"
cmake --install "$SRC_ROOT/zlib-1.3.1/build"

fetch https://github.com/libusb/libusb/releases/download/v1.0.28/libusb-1.0.28.tar.bz2 "$SRC_ROOT/libusb.tar.bz2"
extract_tar_bz2 "$SRC_ROOT/libusb.tar.bz2" "$SRC_ROOT/libusb-1.0.28"
(
    cd "$SRC_ROOT/libusb-1.0.28"
    if [ "$PLATFORM" = "windows" ]; then
        ./configure --host=x86_64-w64-mingw32 --prefix="$PREFIX" --disable-shared --enable-static
    else
        ./configure --prefix="$PREFIX" --disable-shared --enable-static
    fi
    make -j"$(nproc 2>/dev/null || echo 4)"
    make install
)

fetch https://github.com/openssl/openssl/releases/download/openssl-3.0.13/openssl-3.0.13.tar.gz "$SRC_ROOT/openssl.tar.gz"
extract_tar_gz "$SRC_ROOT/openssl.tar.gz" "$SRC_ROOT/openssl-3.0.13"
(
    cd "$SRC_ROOT/openssl-3.0.13"
    if [ "$PLATFORM" = "windows" ]; then
        export CROSS_COMPILE=x86_64-w64-mingw32-
        ./Configure mingw64 no-shared no-tests no-asm no-zlib --prefix="$PREFIX" --openssldir="$PREFIX/ssl"
    else
        ./Configure no-shared no-tests no-asm no-zlib --prefix="$PREFIX" --openssldir="$PREFIX/ssl"
    fi
    make -j"$(nproc 2>/dev/null || echo 4)"
    make install_sw
)

mkdir -p "$PREFIX/lib"
(
    cd "$PREFIX/lib"
    "$CC" -O2 -I"$ROOT/third_party/bounds_checking_function/include" \
        -c "$ROOT"/third_party/bounds_checking_function/src/*.c
    "$AR" rcs libsecurec.a ./*.o
    rm -f ./*.o
)

echo "dependencies installed in $PREFIX"
