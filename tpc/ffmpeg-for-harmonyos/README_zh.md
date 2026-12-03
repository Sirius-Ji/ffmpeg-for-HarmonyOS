# ffmpeg-for-harmonyos 三方库说明

## 功能简介

ffmpeg-for-harmonyos 是面向 OpenHarmony/HarmonyOS NEXT 的音视频基座，基于
FFmpeg n9.0，提供解封装、解码、转码、封装、滤镜、字幕、PiP、GIF/AVI 导出、
RTMP 推流和自定义 AVIO。

## 三方库版本

- ffmpeg-for-harmonyos 1.0.2
- FFmpeg n9.0

## 已适配功能

- arm64-v8a、x86_64 双 ABI
- 音频硬解：AAC/MP3/FLAC
- 视频硬解：H.264/HEVC（设备能力允许时）
- H.264/HEVC 转码、AAC/MP3/Opus/FLAC/WAV 音频转码
- ProRes/DNxHD/QTRLE 解码
- 文字水印、图片水印、旋转、PiP、外挂 SRT/ASS
- GIF/AVI 导出
- RTMP 明文推流
- 自定义 AVIO 4 MB 环形缓冲

## 已知限制

- x86_64 模拟器实测：探针、音频转码、字幕提取、GIF 通过；但
  `h264_ohcodec` 视频编码器 open 失败，视频编码链在 x86_64 上不可用。
- 不内置 TLS，不支持 HTTPS/RTMPS。
- 不支持 RTSP/HLS/DASH/pipe。
- HTTP 输入建议先下载到本地沙盒再转码。
- libass 在 TPC 构建中使用 `--disable-fontconfig`，字体通过 `fontsDir`
  由应用传入沙盒，不依赖系统 fontconfig。

## 编译方法

在 TPC 仓库的 lycium 目录执行：

```bash
cd tpc_c_cplusplus/lycium
./build.sh ffmpeg-for-harmonyos
```

HPKBUILD 通过 `build/tpc-build.sh` 读取 TPC sysroot 和依赖 pkg-config 路径，
再调用仓库现有的 `build/build-ffmpeg.sh` 完成交叉编译。

> TPC 依赖 `libass` 必须使用 `--disable-fontconfig` 构建；见
> `libass-disable-fontconfig.patch`。不要把 fontconfig 重新加入 depends。

## 使用说明

- HAR/SDK 集成：见仓库 `README.md` 的 “Quick Start（HAR）”
- x86_64 真实回归：见 `docs/14-x86_64-regression.md`
- 许可证与组件开关：见 `NOTICE.md`

## 集成方式

+ 应用 HAP 集成：见 `docs/hap_integrate.md`
