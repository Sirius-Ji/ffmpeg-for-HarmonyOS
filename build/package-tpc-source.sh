#!/bin/sh
# Build a deterministic TPC source archive with one wrapper directory:
#   ffmpeg-for-HarmonyOS-1.0.2/
#
# Usage: build/package-tpc-source.sh [output-dir]
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
VERSION=1.0.2
TOP="ffmpeg-for-HarmonyOS-${VERSION}"
OUT=${1:-"${ROOT}/tpc/ffmpeg-for-harmonyos/files"}
ARCHIVE="${OUT}/${TOP}-src.tar.gz"
TMP=$(mktemp -d)
trap 'rm -rf "${TMP}"' EXIT

mkdir -p "${TMP}/${TOP}/build/patches"
mkdir -p "${TMP}/${TOP}/probe_test"
mkdir -p "${TMP}/${TOP}/harmony/ffmpeg_ohos/src/main/cpp"
mkdir -p "${TMP}/${TOP}/third_party"
mkdir -p "${OUT}"

# Build entry points. Do not include prebuilt/, build/<abi>/, dist/, or logs.
cp -a "${ROOT}/build/build-ffmpeg.sh" "${TMP}/${TOP}/build/"
cp -a "${ROOT}/build/tpc-build.sh" "${TMP}/${TOP}/build/"
cp -a "${ROOT}/build/pkg-config-subs" "${TMP}/${TOP}/build/"
cp -a "${ROOT}/build/patches/ffmpeg-close-bframes.patch" \
      "${TMP}/${TOP}/build/patches/"

# Probe test and the reusable capability implementation.
cp -a "${ROOT}/tpc/ffmpeg-for-harmonyos/probe_test/." "${TMP}/${TOP}/probe_test/"
cp -a "${ROOT}/harmony/ffmpeg_ohos/src/main/cpp/capability_report.h" \
      "${TMP}/${TOP}/harmony/ffmpeg_ohos/src/main/cpp/"
cp -a "${ROOT}/harmony/ffmpeg_ohos/src/main/cpp/capability_report.cpp" \
      "${TMP}/${TOP}/harmony/ffmpeg_ohos/src/main/cpp/"

# Licensing and project documentation.
cp -a "${ROOT}/LICENSES" "${TMP}/${TOP}/"
cp -a "${ROOT}/NOTICE.md" "${ROOT}/README.md" "${ROOT}/CHANGELOG.md" "${TMP}/${TOP}/"

# FFmpeg n9.0 source only; dependency source trees are supplied by Lycium.
# Use tar pipe so .git metadata cannot leak into the release archive.
tar -C "${ROOT}" --exclude='.git' -cf - "third_party/ffmpeg" |
    tar -C "${TMP}/${TOP}" -xf -

# Deterministic archive metadata.
rm -f "${ARCHIVE}"
tar --sort=name --mtime='UTC 2026-12-03' --owner=0 --group=0 --numeric-owner \
    -czf "${ARCHIVE}" -C "${TMP}" "${TOP}"

# Hard assertion: every entry must be under the wrapper directory.
first=$(tar -tzf "${ARCHIVE}" | sed -n '1p')
case "${first}" in
    "${TOP}/"|"${TOP}") ;;
    *) echo "bad archive top-level: ${first}" >&2; exit 1 ;;
esac
if tar -tzf "${ARCHIVE}" | grep -v "^${TOP}/" >/dev/null 2>&1; then
    echo "archive contains entries outside ${TOP}/" >&2
    exit 1
fi

# Recompute the hash from the actual archive, never from a stale value.
sha512sum "${ARCHIVE}" > "${OUT}/ffmpeg-for-HarmonyOS-${VERSION}-src.sha512"
printf 'archive=%s\n' "${ARCHIVE}"
cat "${OUT}/ffmpeg-for-HarmonyOS-${VERSION}-src.sha512"
