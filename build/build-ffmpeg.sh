#!/bin/bash
# Cross-build FFmpeg (n9.0) for HarmonyOS NEXT / OpenHarmony, API20+ baseline.
# 用法: build/build-ffmpeg.sh [arm64-v8a|x86_64|all]
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
# 可复现构建：固定源码时间戳，避免 __DATE__/版本串随构建时间变化。
# MSYS2 里通常没有 git，回退到 Windows 自带 Git。
GIT_BIN=$(command -v git 2>/dev/null || true)
if [ -z "$GIT_BIN" ] && [ -x "/c/Program Files/Git/cmd/git.exe" ]; then
  GIT_BIN="/c/Program Files/Git/cmd/git.exe"
fi
if [ -n "$GIT_BIN" ]; then
  SOURCE_DATE_EPOCH=$("$GIT_BIN" -C "$ROOT" log -1 --format=%ct 2>/dev/null || echo 0)
else
  SOURCE_DATE_EPOCH=0
fi
export SOURCE_DATE_EPOCH
# NDK 位置：优先 NDK 变量，其次 .tools/ndk 软链，最后按 DevEco 默认安装位置（可用 DEVECO_HOME 覆盖）
DEVECO_HOME=${DEVECO_HOME:-/d/Program Files/DevEco Studio}
NDK=${NDK:-"$ROOT/.tools/ndk"}
if [ ! -d "$NDK/llvm/bin" ]; then
  NDK="$DEVECO_HOME/sdk/default/openharmony/native"
fi
SRC="$ROOT/third_party/ffmpeg"
OUT="$ROOT/prebuilt"
LOGS="$ROOT/build-logs"

# FFmpeg source patch: explicitly disable H.264 encoder B-frames (third_party is untracked)
FF_BFRAME_PATCH="$ROOT/build/patches/ffmpeg-close-bframes.patch"
if [ -f "$FF_BFRAME_PATCH" ]; then
  if [ -n "$GIT_BIN" ] && ( cd "$SRC" && "$GIT_BIN" apply --check "$FF_BFRAME_PATCH" >/dev/null 2>&1 ); then
    ( cd "$SRC" && "$GIT_BIN" apply "$FF_BFRAME_PATCH" )
  elif [ -n "$GIT_BIN" ] && ( cd "$SRC" && "$GIT_BIN" apply -R --check "$FF_BFRAME_PATCH" >/dev/null 2>&1 ); then
    :
  else
    echo "FFmpeg B-frame patch neither applies nor is already applied" >&2
    exit 1
  fi
fi
JOBS=${JOBS:-$(nproc)}
# Optional TPC/Lycium adapter flags. Empty in the normal in-repo build.
TPC_EXTRA_CFLAGS=${TPC_EXTRA_CFLAGS:-}
TPC_EXTRA_LDFLAGS=${TPC_EXTRA_LDFLAGS:-}
TPC_PKG_CONFIG_PATH=${TPC_PKG_CONFIG_PATH:-}
TPC_PKG_CONFIG_BIN=${TPC_PKG_CONFIG_BIN:-}
LLVM="$NDK/llvm/bin"
SYSROOT="$NDK/sysroot"

# 路径含空格时不能把 --sysroot 直接塞进 configure（它拼进 CFLAGS 时不加引号），
# wrapper 里已经带了一份 sysroot，所以这种情况直接不传。
SYSFLAG=""
case "$SYSROOT" in
  *" "*) SYSFLAG="" ;;
  *)     SYSFLAG="--sysroot=$SYSROOT" ;;
esac

mkdir -p "$OUT" "$LOGS" "$ROOT/build"

log() { printf '\n==> %s\n' "$*"; }

wrapper() { # arch triple
  local arch=$1 triple=$2 dir="$ROOT/build/toolchain/$arch"
  mkdir -p "$dir"
  cat > "$dir/cc" <<EOF
#!/bin/sh
exec "$LLVM/clang.exe" --target=$triple --sysroot="$SYSROOT" "\$@"
EOF
  cat > "$dir/cxx" <<EOF
#!/bin/sh
exec "$LLVM/clang++.exe" --target=$triple --sysroot="$SYSROOT" "\$@"
EOF
  # configure 会不加引号地展开 \$nm/\$ar/\$ranlib/\$strip，NDK 路径里有空格就会断，
  # 所以这些也统一走无空格路径的 wrapper。
  local t
  for t in ar ranlib nm strip; do
    cat > "$dir/$t" <<EOF
#!/bin/sh
exec "$LLVM/llvm-$t.exe" "\$@"
EOF
  done
  chmod +x "$dir"/*
  echo "$dir"
}

build_one() {
  local abi=$1 arch=$2 triple=$3
  local tdir bdir
  tdir=$(wrapper "$arch" "$triple")
  bdir="$ROOT/build/$abi"
  rm -rf "$bdir"
  mkdir -p "$bdir"
  cd "$bdir"

  local extra="--disable-asm"
  [ "$arch" = "x86_64" ] && extra="--disable-x86asm"

  log "configure $abi"
  export PKG_CONFIG_PATH="${TPC_PKG_CONFIG_PATH:+$TPC_PKG_CONFIG_PATH:}$OUT/$abi/lib/pkgconfig"
  export FT_PREFIX="$OUT/$abi"
  export HB_PREFIX="$OUT/$abi"
  export SUBS_PREFIX="$OUT/$abi/subs"
  "$SRC/configure" \
    --target-os=linux \
    --arch="$arch" \
    --enable-cross-compile \
    --cc="$tdir/cc" \
    --cxx="$tdir/cxx" \
    --pkg-config="${TPC_PKG_CONFIG_BIN:-$ROOT/build/pkg-config-subs}" \
    --ld="$tdir/cc" \
    --ar="$tdir/ar" \
    --ranlib="$tdir/ranlib" \
    --nm="$tdir/nm" \
    --strip="$tdir/strip" \
    --host-cc="${HOSTCC:-$tdir/cc}" \
    $SYSFLAG \
    --extra-cflags="-D__MUSL__ -I$OUT/$abi/include -I$OUT/$abi/include/freetype2 -I$OUT/$abi/include/harfbuzz -I$OUT/$abi/subs/include -ffile-prefix-map=$ROOT=/build ${TPC_EXTRA_CFLAGS}" \
    --extra-ldflags="-Wl,-z,max-page-size=16384 -L$OUT/$abi/lib -L$OUT/$abi/subs/lib ${TPC_EXTRA_LDFLAGS}" \
    --prefix="$OUT/$abi" \
    --enable-shared --disable-static \
    --disable-programs --disable-doc --disable-avdevice \
    --enable-network --disable-iconv --disable-autodetect \
    --disable-vulkan \
    --disable-everything \
    --enable-avformat --enable-avcodec --enable-avutil --enable-swresample --enable-avfilter --enable-swscale \
    --enable-libfreetype --enable-libharfbuzz --enable-libass --enable-filter=drawtext,scale,overlay,format,crop,trim,setpts,hue,colorlevels,colorchannelmixer,colorbalance,colortemperature,atempo,atrim,asetpts,afreqshift,aecho,volume,aformat,aresample,alimiter,rotate,subtitles,ass,palettegen,paletteuse,amix,split \
    --enable-ohcodec \
    --enable-decoder=h264_oh,hevc_oh,h264,hevc,aac,ac3,eac3,alac,ape,dca,flac,mp3,mp3float,opus,pcm_s16le,pcm_s24le,pcm_s32le,wmav2,png,mjpeg,srt,subrip,ass,webvtt,prores,dnxhd,qtrle,movtext \
    --enable-encoder=aac,alac,flac,pcm_s16le,pcm_s24le,libmp3lame,opus,h264_oh,hevc_oh,srt,ass,webvtt,gif \
    --enable-parser=aac,ac3,dca,flac,h264,hevc,mpegaudio,opus,srt,ass,webvtt \
    --enable-demuxer=mov,matroska,ogg,flac,ape,dsf,wav,mp3,aac,tta,wv,caf,asf,mpegts,flv,image2,srt,ass,webvtt,mxf,avi \
    --enable-muxer=mp4,mov,ipod,mp3,flac,wav,matroska,adts,ogg,opus,mpegts,flv,srt,ass,webvtt,gif,avi \
    --enable-libmp3lame \
    --enable-zlib \
    --enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb \
    --enable-protocol=file,tcp,udp,http,rtmp \
    $extra \
    > "$LOGS/configure-$abi.log" 2>&1 || {
      log "configure FAILED ($abi)"; tail -40 "$LOGS/configure-$abi.log"; return 1; }

  log "make $abi (-j$JOBS)"
  make -j"$JOBS" FF_WHOLE_LIBS="${TPC_WHOLE_LIBS:-$OUT/$abi/lib/libharfbuzz.a $OUT/$abi/lib/libfreetype.a}" > "$LOGS/build-$abi.log" 2>&1 || {
    log "make FAILED ($abi)"; tail -40 "$LOGS/build-$abi.log"; return 1; }

  log "install $abi -> $OUT/$abi"
  make install > "$LOGS/install-$abi.log" 2>&1 || {
    log "install FAILED ($abi)"; tail -20 "$LOGS/install-$abi.log"; return 1; }

  log "$abi done: $(du -sh "$OUT/$abi" | cut -f1)"
}

case "${1:-all}" in
  arm64-v8a) build_one arm64-v8a aarch64 aarch64-linux-ohos ;;
  x86_64)    build_one x86_64 x86_64 x86_64-linux-ohos ;;
  all)       build_one arm64-v8a aarch64 aarch64-linux-ohos
             build_one x86_64 x86_64 x86_64-linux-ohos ;;
  *) echo "usage: $0 [arm64-v8a|x86_64|all]"; exit 2 ;;
esac
