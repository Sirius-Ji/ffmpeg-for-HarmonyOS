# x86_64 模拟器功能回归报告

> 日期：2026-12-03  
> 设备：HarmonyOS 6.0.0 (API 20) 平板模拟器  
> hdc：`127.0.0.1:5555`  
> 工程：v1.0.0（tag `v1.0.0`）  
> 结论：**部分通过，视频编码链失败；不能更新为 x86 全绿声明**

## 1. 环境与安装

```text
hdc list targets
127.0.0.1:5555

设备 ABI
x86_64

设备系统
emulator 6.0.0.48(SP1DEVC00E32R1P1log)
API 20
```

工程 `entry/build-profile.json5` 的 native `abiFilters` 已包含 `arm64-v8a,x86_64`；HAP 内含 x86_64 FFmpeg 动态库。

首次安装因 `compatibleSdkVersion=26.0.0` 被设备拒绝（错误 9568297）。临时把本地 `harmony/build-profile.json5` 调整为：

```text
compatibleSdkVersion: "6.0.0(20)"
targetSdkVersion: "6.0.0(20)"
```

之后安装成功：

```text
install bundle successfully
```

## 2. 探针

### 音频硬解

```text
aac   capability=true  OH.Media.Codec.Decoder.Audio.AAC
mp3   capability=true  OH.Media.Codec.Decoder.Audio.Mpeg
flac  capability=true  OH.Media.Codec.Decoder.Audio.Flac
```

AAC/FLAC 在 44.1k/48k/96k 配置成功；MP3 96k 失败属于能力边界。

### 视频解码

```text
h264  capability=true  hardware=false  creatable=true  4096x4096@120
hevc  capability=false creatable=false
```

x86 模拟器可创建 H.264 解码器，没有 H.265 能力。  
这是**解码**能力，不代表编码。

## 3. 通过项

### 音频转码：全通过

真实日志：

```text
format=aac   in=44100/2 out=48000/2 bytes=59555
format=mp3   in=44100/2 out=48000/2 bytes=87596
format=opus  in=44100/2 out=48000/2 bytes=43797
format=flac  in=44100/2 out=44100/2 bytes=83361
format=wav   in=44100/2 out=44100/2 bytes=635118
```

### 内嵌字幕提取：通过

```text
extracted.srt
207 B
UTF-8
3 条 SRT
```

### GIF 导出：通过

```text
x86_gif_out.gif
16,119,772 B
640x360
119 frames
duration=4.93s
```

说明 GIF encoder/palette 图在 x86 上工作正常。

### 自定义 AVIO：文件生成通过，播放失败

```text
avio_output.mp4
2,202,261 B
h264 853x480
aac
```

但播放日志：

```text
[vbuf] done bufferMode=1 pushed=120 rendered=110 dropped=11 renderFail=110
[vbuf] done bufferMode=1 pushed=120 rendered=119 dropped=2  renderFail=119
```

`renderFail` 几乎等于帧数，x86 模拟器的 NativeWindow CPU 上传路径没有真正渲染成功。  
因此：**AVIO 解包/remux 通过，x86 播放不通过。**

## 4. 失败项：所有 H.264 视频编码路径

测试了源时间轴三组、ProRes、AVI。结果完全一致：

```text
[vtrans] stage=3 video decode/encode
[vtrans] output 1280x720 res=720p
[vtrans] frame_stats decoded=0 trimmed=0 filtered=0 encoded=0 muxed=0
[vtrans] failed=5
```

`failed=5` 对应 `video_transcode.cpp` 的：

```c
venc = avcodec_alloc_context3(e);
er = avcodec_open2(venc, e, &opts);
if (er < 0) failed = 5;
```

`e` 为 `h264_ohcodec`。即：

- 输入、音频解码、AAC 编码正常；
- H.264 解码器可探测；
- **x86_64 模拟器上 `h264_ohcodec` 编码器 open 失败**；
- 从未进入视频帧处理，所有视频产物为空。

受此阻塞，以下模块无法执行（不是通过）：

- AVI 导出
- 文字水印 / 图片水印 / 旋转
- PiP 叠加
- 外挂 SRT/ASS 渲染
- ProRes 转 H264
- 源时间轴三组（解码+滤镜+编码）
- HTTP 转码
- RTMP 推流（依赖编码产物）

## 5. HTTP / RTMP

- HTTP 测试入口在模拟器上 `open input failed`，当时没有可用的本地 HTTP 服务；未进入视频编码阶段，不能作为协议结论。
- RTMP 服务器已启动，但 UI 未产生服务器 session；未完成 x86 RTMP 验收。
- 这两个网络项不能算通过。

## 6. 根因判断

不是指令集崩溃，也不是内存对齐崩溃：

- x86_64 的 FFmpeg 解码、音频编码、GIF 编码都正常；
- 只有 `h264_ohcodec` 编码器 open 失败。

说明问题在 **HarmonyOS x86_64 模拟器的 OHCodec 视频编码器能力**，不是 FFmpeg 通用代码路径。

## 7. 建议

1. 先在模拟器侧确认是否存在可用的 H.264 视频编码 MIME；如果没有，不要强行把 arm64 硬编码假设搬到 x86。
2. 若要支持 x86 视频转码，需要为 x86 增加一条明确的软件 H.264 编码路径；这会改变编码链、体积基线和性能预期，不能静默改。
3. 在解决之前，README 的 x86_64 声明保持“仅 CI 编译/符号校验”，并补充本次 `failed=5` 证据。
4. AVIO 播放的 `renderFail` 也要单独修 NativeWindow 渲染路径，不能把 `pushed/rendered` 当作播放成功。

## 8. 复现命令

```bash
hdc -t 127.0.0.1:5555 shell aa start -a EntryAbility -b com.siriusji.ffmpegohos
hdc -t 127.0.0.1:5555 shell uitest uiInput click 160 971   # 源时间轴三组
hdc -t 127.0.0.1:5555 shell hilog -x -T FFM1 | grep -E 'stage=|failed|frame_stats|renderFail'
```
