# NOTICE

ffmpeg-for-HarmonyOS v1.0.1 is distributed under the **GNU Lesser General
Public License v2.1 or later (LGPL-2.1-or-later)**.

## Shipped shared libraries (8)

| Library | Role | License |
|---|---|---|
| libavcodec.so.63 | codec core | LGPL-2.1-or-later |
| libavformat.so.63 | container I/O | LGPL-2.1-or-later |
| libavutil.so.61 | utility | LGPL-2.1-or-later |
| libswresample.so.7 | audio resample | LGPL-2.1-or-later |
| libavfilter.so.12 | filter graph | LGPL-2.1-or-later |
| libswscale.so.10 | image scale | LGPL-2.1-or-later |
| libmp3lame.so.0 | MP3 encoder | LGPL-2.1-or-later |
| libffz.so.1 | zlib 1.3.1, SONAME-renamed | zlib License |

`libc++_shared.so` is **not shipped**. The host application must provide the
NDK C++ runtime matching its own toolchain.

## Statically linked dependencies

- **FreeType 2.13.2** — FTL (FreeType License), `LICENSES/FreeType-FTL.txt`
- **HarfBuzz 8.3.0** — MIT, `LICENSES/HarfBuzz-MIT.txt`
- **libass 0.17.3** — ISC, `LICENSES/libass-ISC.txt`
- **FriBidi 1.0.16** — LGPL-2.1-or-later, `LICENSES/FriBidi-LGPL-2.1.txt`
- **fontconfig 2.14.2** — MIT-style, `LICENSES/fontconfig-MIT.txt`
- **Expat 2.7.1** — MIT, `LICENSES/expat-MIT.txt`
- **libunibreak 6.1** — zlib-style, `LICENSES/libunibreak-zlib.txt`

These are linked into `libavfilter.so.12` for `drawtext` and `subtitles`.

## FFmpeg build configuration (v1.0.1)

以下是生成 v1.0.1 产物的完整组件开关（与 `build/build-ffmpeg.sh` 一致）：

```text
--enable-network
--enable-protocol=file,tcp,udp,http,rtmp
--disable-tls
--enable-zlib
--enable-avformat --enable-avcodec --enable-avutil
--enable-swresample --enable-avfilter --enable-swscale
--enable-ohcodec

--enable-filter=drawtext,scale,overlay,format,crop,trim,setpts,
  hue,colorlevels,colorchannelmixer,colorbalance,colortemperature,
  atempo,atrim,asetpts,afreqshift,aecho,volume,aformat,aresample,
  alimiter,rotate,subtitles,ass,palettegen,paletteuse,amix,split

--enable-decoder=h264_oh,hevc_oh,h264,hevc,aac,ac3,eac3,alac,ape,
  dca,flac,mp3,mp3float,opus,pcm_s16le,pcm_s24le,pcm_s32le,
  wmav2,png,mjpeg,srt,subrip,ass,webvtt,prores,dnxhd,qtrle,movtext

--enable-encoder=aac,alac,flac,pcm_s16le,pcm_s24le,libmp3lame,opus,
  h264_oh,hevc_oh,srt,ass,webvtt,gif

--enable-parser=aac,ac3,dca,flac,h264,hevc,mpegaudio,opus,srt,ass,webvtt

--enable-demuxer=mov,matroska,ogg,flac,ape,dsf,wav,mp3,aac,tta,wv,
  caf,asf,mpegts,flv,image2,srt,ass,webvtt,mxf,avi

--enable-muxer=mp4,mov,ipod,mp3,flac,wav,matroska,adts,ogg,opus,
  mpegts,flv,srt,ass,webvtt,gif,avi

--enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb
--enable-libmp3lame
--enable-libfreetype --enable-libharfbuzz --enable-libass
--disable-gpl --disable-nonfree --disable-libx264 --disable-libx265
--disable-asm (arm64), --disable-x86asm (x86_64)
```

网络与安全边界：

```text
protocols: file,tcp,udp,http,rtmp
CONFIG_NETWORK=1
CONFIG_TLS=0
TLS/OpenSSL: NOT linked
pipe protocol: NOT enabled
RTSP/HLS/DASH: NOT enabled
```

`rtmp://` 为明文推流；不包含 `rtmps://`、`https://` 或任何 TLS 库。

## Source and licenses

- FFmpeg: LGPL-2.1-or-later, `LICENSES/FFmpeg-LGPL-2.1.txt`
- zlib: zlib License (see upstream `zlib.h`)
- FreeType: FTL / GPLv2 dual-licensed; this distribution uses FTL
- HarfBuzz: MIT
- libass/FriBidi/fontconfig/Expat/libunibreak: see `LICENSES/`, statically linked for subtitles

The corresponding source archives and build patches are in the repository.
