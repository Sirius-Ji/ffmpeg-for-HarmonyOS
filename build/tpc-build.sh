#!/bin/sh
# TPC/Lycium adapter for ffmpeg-for-HarmonyOS.
#
# Usage:
#   build/tpc-build.sh <arch> <tpc-sysroot> <pkg-config-path>
#
# The Lycium HPKBUILD supplies dependency prefixes under
# ${LYCIUM_ROOT}/usr/<package>/<arch>. This adapter translates those
# prefixes into the existing build/build-ffmpeg.sh flag hooks.
set -eu

ARCH=${1:?arch required}
SYSROOT=${2:?sysroot required}
PKGCONFIG=${3:?pkgconfig path required}
ROOT=$(cd "$(dirname "$0")/.." && pwd)

if [ -z "${LYCIUM_ROOT:-}" ]; then
    echo "LYCIUM_ROOT is required" >&2
    exit 1
fi
LYCIUM_USR="${LYCIUM_ROOT}/usr"

CFLAGS_EXTRA="-I${SYSROOT}/usr/include"
LDFLAGS_EXTRA="-L${SYSROOT}/usr/lib -Wl,-rpath-link,${SYSROOT}/usr/lib"

# Keep in sync with HPKBUILD depends. fontconfig is intentionally absent:
# libass is built with --disable-fontconfig and fonts are supplied via fontsDir.
for dep in freetype2 harfbuzz lame libass fribidi libunibreak libexpat zlib libpng_1_6_59; do
    prefix="${LYCIUM_USR}/${dep}/${ARCH}"
    [ -d "${prefix}/include" ] && CFLAGS_EXTRA="${CFLAGS_EXTRA} -I${prefix}/include"
    [ -d "${prefix}/lib" ] && LDFLAGS_EXTRA="${LDFLAGS_EXTRA} -L${prefix}/lib"
done

# FreeType exposes its public headers one level deeper.
if [ -d "${LYCIUM_USR}/freetype2/${ARCH}/include/freetype2" ]; then
    CFLAGS_EXTRA="${CFLAGS_EXTRA} -I${LYCIUM_USR}/freetype2/${ARCH}/include/freetype2"
fi

export TPC_EXTRA_CFLAGS="${CFLAGS_EXTRA}"
export TPC_EXTRA_LDFLAGS="${LDFLAGS_EXTRA}"
export TPC_PKG_CONFIG_PATH="${PKGCONFIG}"
export TPC_PKG_CONFIG_BIN="${TPC_PKG_CONFIG_BIN:-pkg-config}"
# TPC dependencies are dynamic here; do not append the in-repo static archives.
export TPC_WHOLE_LIBS=""

# build-ffmpeg.sh expects an NDK directory with llvm/ and sysroot/.
if [ -z "${NDK:-}" ] && [ -n "${OHOS_SDK:-}" ] && [ -d "${OHOS_SDK}/native" ]; then
    export NDK="${OHOS_SDK}/native"
fi

sh "${ROOT}/build/build-ffmpeg.sh" "${ARCH}"

# Build the device-side pure C++ probe used by HPKCHECK.
PROBE_CMAKE_ARGS=""
if [ -n "${OHOS_SDK:-}" ] && [ -f "${OHOS_SDK}/native/build/cmake/ohos.toolchain.cmake" ]; then
    PROBE_CMAKE_ARGS="-DCMAKE_TOOLCHAIN_FILE=${OHOS_SDK}/native/build/cmake/ohos.toolchain.cmake -DOHOS_ARCH=${ARCH}"
fi
cmake -S "${ROOT}/probe_test" -B "${ROOT}/build/${ARCH}/probe_test" \
    -DCMAKE_BUILD_TYPE=Release \
    ${PROBE_CMAKE_ARGS} \
    -DFFMPEG_INCLUDE_DIR="${ROOT}/prebuilt/${ARCH}/include" \
    -DFFMPEG_LIB_DIR="${ROOT}/prebuilt/${ARCH}/lib"
cmake --build "${ROOT}/build/${ARCH}/probe_test" --config Release
cp "${ROOT}/build/${ARCH}/probe_test/probe_test" "${ROOT}/build/${ARCH}/probe_test.bin"


