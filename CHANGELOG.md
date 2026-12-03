# Changelog

所有值得注意的变更都记在这里。版本号遵循 [SemVer](https://semver.org/lang/zh-CN/)。

## v1.0.2（2026-12-03）

### Fixed

- `feedNetworkData` 统一返回 `{ accepted, full }`，修复文档承诺与二进制键名不一致。
- `extractSubtitle` 改为强类型 `ExtractSubtitleOptions`，支持 `trackIndex` 与 `srt|ass`。
- 新增 `capabilityReport()`，返回设备可用编码器列表。
- 无可用视频编码器时返回结构化错误 `no_available_video_encoder`，不再只抛 `failed=5`。

### Compatibility

- 撤销 v0.4.0 移除旧 `videoTranscode` 的计划，为兼容 0.x 接入方保留该 API。
- 承诺 1.x ArkTS 公共 API 向后兼容；废弃先标 `@deprecated` 并保留至少一个 minor。

### Notes

- 不重写已发布历史；不新增 HLS/RTSP/TLS/专业软编。

## v1.0.1（2026-12-03）

### Documentation

- 归档 x86_64 模拟器实测：探针/音频/字幕/GIF 通过，H.264 视频编码因 `h264_ohcodec` open 失败（stage=5）未通过。
- README 更新 x86_64 真实边界，并记录仓库历史大文件导致 clone 较慢的事实。
- docs/14-x86_64-regression.md 纳入版本库。
- HANDOFF 保持本地忽略，不进入 Git。

### Notes

- 不重写已发布历史；不新增 HLS/RTSP/TLS/专业软编。

## v1.0.0（2026-12-03）

### Added

- 统一 `OpenInputWithPolicy`：file / http,tcp / rtmp / custom 白名单入口。
- `stopPush()`、`pushStatus()`：推流后台线程、停止标志、bytesSent/durationMs/error。
- `extractSubtitle(..., options?)`：trackIndex 与 srt/ass 格式。
- `feedNetworkData` 返回 `{accepted, full}` 背压信息。
- `--disable-tls` 明确记录为刻意设计，不引入 Apache-2.0 OpenSSL。

### Known limitation

受限于当前开发环境，x86_64 架构产物仅保证 CI 编译通过和符号完整；当前版本仅提供 arm64-v8a 的真机运行验收证据。
建议使用 x86_64 模拟器的开发者先运行 probe 接口进行兼容性自检。

## v0.4.2（2026-12-03）

### Fixed

- `pushStream` 输入只允许 `file`，RTMP 输出只允许 `rtmp`；不引入 TLS。
- `openUrlWithCustomIo` 拒绝真实 URL，协议白名单强制 `file`，关闭 SSRF 入口。
- `BUILD-INFO` 恢复 `components:` 审计段，记录 protocols/network/tls 和组件清单。

### Documentation

- NOTICE 补齐 v0.4.2 configure 开关与组件，便于一比一复现产物。
- README 清理 `--disable-network` 旧描述，补 TLS 架构声明、`feedNetworkData` 契约和 RTMP 明文警告。
- `NapiResult` 补 `warnings?: string[]`。

## v0.4.1（2026-12-03）

### Added

- RTMP 推流入口 `pushStream(src, rtmpUrl)`：FLV muxer + RTMP，无 TLS。
- 自定义 AVIO 原型：4 MB 有界 ring、阻塞 read、stop 返回 `AVERROR_EXIT`、seek `ENOSYS`。
- 测试入口：AVIO 伪网络拉流、RTMP 推流。

### Changed

- 网络协议保留 `file,tcp,udp,http,rtmp`；pipe 未验收，不纳入正式支持。
- HTTP 实时转码边界继续保留：建议先下载到本地沙盒。

## v0.4.0（2026-12-03）

### Added

- ProRes / DNxHD/DNxHR / QTRLE 解码（仅解码，不含软编）。
- GIF 导出：palettegen/paletteuse/split + gif muxer；AVI 导出：H.264 + PCM。
- `extractSubtitle`：MKV/MP4 内嵌字幕提取，不经 libavfilter。
- PiP 双输入 amix 混流：主视频音频 + PiP 音频，支持 mainVol/pipVol。
- 极简 HTTP 协议面：file/tcp/udp/http，无 TLS。

### Fixed

- ProRes 10-bit YUV422 转 NV12 走 swscale。
- AVI 播放：补 avi demuxer；无 PTS 时按 dts/帧率合成。
- Surface zero-copy 卡首帧：NAPI 默认回退 bufferMode 并打 WARN。

### Known boundaries

- HTTP 实时转码在简单 HTTP 服务上可能因探测/断连出现 `-1094995529`，建议先下载到本地沙盒。
- 软编专业格式未开放；ProRes/DNxHD 仅解码。

## v0.3.4（2026-12-02）

### Changed

- per-ABI ZIP 的 BUILD-INFO 改为与 SDK/HAR 相同的“路径 size sha256”清单，移除第二套解析格式。
- `videoTranscodeStatus()` 的最终 JSON 增加 decoded/trimmed/filtered/encoded/muxed 五个计数器。
- `videoTranscode()` 启动返回增加 `warnings: []`；WebVTT source 跳过、字幕文件缺失、字体目录无字体时返回告警。
- 临时字幕文件统一为 `.ffohos_sub_*.tmp`，创建时 0600，转码前清扫；临时目录不可写时回退到 sandbox cache。
- release_notes 改为 v0.3.4 字幕源时间轴 + frame_stats 说明；修复 README 尾反引号/双句号并补 timebase 字段。
- versionCode 3030400。

### Fixed

- 在 source 时间轴模式下，经过 trim 和 speed 换算后，PTS 小于 0 的字幕条目将被直接丢弃，以防止 libass 渲染异常。

- 负时间字幕条目行为明确：source 模式下换算后 PTS < 0 的条目直接丢弃。
## v0.3.3（2026-12-02）

### Added

- `subtitleTimebase`: `source`（默认）/ `output`。source 模式在 C++ 侧把 SRT/ASS 源时间换算成输出时间，写入 cacheDir 临时文件后交给原 `subtitles` 滤镜。
- source 模式支持负时间裁剪、trimEnd 裁剪、speed 0.25–4 换算；WebVTT 在 source 下明确跳过并打 WARN。
- 四层帧数统计：`decoded_frames / trimmed_frames / filtered_frames / encoded_frames / muxed_frames`，任一关系不成立打 WARN。
- `check-release.py` 增加 versionCode 单调性门禁和 `ffprobe -count_frames` 基准/防假门禁。

### Changed

- 旧字幕测试用例显式使用 `"subtitleTimebase":"output"`；新增源时间轴 SRT/ASS 用例。
- versionCode 统一公式：`3_000_000 + MAJOR*1_000_000 + MINOR*10_000 + PATCH*100 + BUILD`；v0.3.3 为 `3030300`。
- 临时字幕文件使用 `subtitleTempDir`（App cacheDir），RAII 清理。

### Fixed

- 字幕在 trim+speed 下的源时间/输出时间错位。
- 旧 `vpackets` 被误当 mux 层帧数的口径问题。

## v0.3.2（2026-11-17）

### Changed

- HAR 瘦身：移除 RELINK/，仅保留 LICENSES/；RELINK 仍在 SDK ZIP 和 per-ABI ZIP 中提供。
- README 资产名改为带版本号的 `ffmpeg_ohos-v0.3.2.har`，避免复制脚本 404。
- 合并重复许可：移除 `LGPL-2.1.txt` 与 `FreeType-LICENSE.txt`，统一使用 `FFmpeg-LGPL-2.1.txt` / `FreeType-FTL.txt`。
- bundleName 改为 `com.siriusji.ffmpegohos`；versionCode 3000003。

### Fixed

- GitHub Actions `ci / source-checks` 的 YAML 解析错误：step 的 `name` 与 `run` 被挤在同一行。
- CI 从 `BuildProfile.ets` 派生 `RELEASE_TAG`，不再依赖尚未推送的本地 tag。

## v0.3.1（2026-11-17）

**Audit 修复版。** v0.3.0 初版存在对外接口契约缺失与打包不全：`Index.d.ts` 缺 7 参数/类型、`fontsDir` 大小写兼容缺失、HAR/SDK/per-ABI ZIP 漏 LICENSES 与 RELINK、SHA256SUMS 有幽灵条目、HAR 与 ZIP 二进制不一致。

### Fixed

- 修复 v0.3.0 打包脚本漏拷 LICENSES 与 RELINK 的问题：HAR、SDK ZIP、per-ABI ZIP 均包含完整合规材料。
- 补全 `Index.d.ts` 的 7 参数 `videoTranscode` 与 `TranscodeOptions` 类型。
- 修复 `fontsDir` 大小写兼容：C++ 同时接受 `fontsDir` 与 `fontsdir`。
- 清理 SHA256SUMS 幽灵条目：打包前清空 dist/release，并断言每个 SUMS 条目都对应实际资产。
- 统一 HAR 与 ZIP 的二进制来源（同一 prebuilt 字节）。
- versionCode 升至 3000102；bundleName 保持产品当前决定。

## v0.3.0（2026-11-17）

### Added

- libass/字幕：SRT、ASS、WebVTT，VideoPlan `subtitlePath/fontsDir/subtitleStyle`，fontsdir 与 force_style 支持。
- 视频滤镜链重构：VideoPlan、trim/crop/color、任意坐标水印、图片旋转、PiP 2–6s。
- 音频滤镜图：atrim/atempo/afreqshift/aecho/volume/alimiter。
- 时间轴修复：滤镜 PTS 映射到输出时间轴；硬编 filter/encoder 帧数监控。
- 降级：字幕缺失跳过、fontsdir 为空告警、SRT 默认字体 fallback。
- 合规：FriBidi/fontconfig/libass 静态依赖、licenses、app 侧 relink `.o` 与链接命令。

### Changed

- 旧 `videoTranscode(...)` 标记 deprecated（v0.4.0 移除）；兼容层保留。
- 版本统一 0.3.0；双 ABI 编译产物保留。
- x86_64 运行验收未包含在本版本证据中，已写入 README。

### Fixed

- ASS/SRT/PiP 在倍速与慢放下的输出时间轴偏移。
- 冒号 `force_style` 值转义；SRT 默认字体缺失无字幕。
- 发布门禁新增 frame count mismatch 监控。

## v0.2.2（2026-11-15）

M5.2 深度工程重塑：全量重链、单一源打包、发布门禁与合规补全。

### Fixed

- **P0 增量残留**：`build/build-ffmpeg.sh` 每次编译前强删 `build/<abi>`；libavformat/libavcodec 全部 NEEDED 统一为 `libffz.so.1`，不再出现 `libz.so`。
- **P0 哈希不一致**：HAR、SDK ZIP、per-ABI ZIP 全部基于同一份 `prebuilt/<abi>`；HAR 与 ZIP 的 BUILD-INFO 由实际打包字节实时生成。
- **libc++_shared.so**：HAR 继续排除，宿主 App 提供匹配的 NDK C++ runtime。

### Added

- **发布门禁**：`check-release.py` 调用 `check-artifacts.py`：
  - 所有 `.so` 的 DT_NEEDED 必须在包内或系统/宿主白名单内；`libz.so` 直接失败。
  - HAR/SDK 的 BUILD-INFO 与实际文件逐字节 sha256 匹配。
  - `SHA256SUMS.txt` 覆盖 Release 目录所有文件（HAR、SDK ZIP、两个 per-ABI ZIP、所有 BUILD-INFO）。
- **合规文件**：`LICENSES/FreeType-FTL.txt`、`LICENSES/HarfBuzz-MIT.txt`、`LICENSES/FFmpeg-LGPL-2.1.txt`；SDK ZIP 包含 `NOTICE.md` 与 `LICENSES/`。
- **NOTICE.md**：更新 8 库清单、静态链接 freetype/harfbuzz、含 png/mjpeg/image2/avfilter 的准确编译开关。

### Changed

- 版本统一 `0.2.2`；HAR release 构建 `DEBUG=false`，无 `com.example` bundle 元数据。
- README ABI 承诺补全 `.so.12` / `.so.10` / `.so.0` / `.so.1`。
- 双形态包：`ffmpeg_ohos-v0.2.2.har`、`ffmpeg-ohos-sdk-v0.2.2.zip`。

## v0.2.1（2026-11-15）

M5.1 工程化修复：双形态发布（HAR + ZIP SDK），并清理审计发现的依赖缺陷。

### Added

- **ZIP SDK**：`ffmpeg-ohos-sdk-v0.2.1.zip`，含 `include/`、`lib/<abi>/`、示例 `CMakeLists.txt`、`BUILD-INFO.txt`。
- **HAR 根目录 `BUILD-INFO.txt`**：ABI、SONAME、sha256 清单。
- **23 个类型化 ArkTS 方法**（此前 CHANGELOG 误写 20 个）。

### Fixed

- **libc++_shared.so 冗余**：从 HAR 排除，宿主 App 使用自身 NDK 版本。
- **libz 缺陷**：zlib 1.3.1 重编为 `libffz.so.1`（`-soname libffz.so.1`），16KB 页对齐；`libavcodec.so.63` 的 NEEDED 更新为 `libffz.so.1`。
- **Scope**：`@ohos/ffmpeg_ohos` → `@sirius/ffmpeg_ohos`，避免占用官方保留 scope。
- **版本/构建模式**：统一 `0.2.1`，HAR 为 release 构建（`DEBUG=false`），不携带 `com.example` bundle 元数据。

### Changed

- README Quick Start 改为 `@sirius/ffmpeg_ohos`，删除旧版 libavfilter 移除说明。
- 发布集从 7 库变为 8 库：avcodec / avformat / avutil / swresample / avfilter / swscale / mp3lame / ffz。

## v0.2.0-m5.0-har（2026-11-15）

M5.0 把底层 FFmpeg 基建封装为可 `ohpm` 引用的 HAR 模块，entry 退化为纯 ArkTS 测试壳。

### Added

- **`@ohos/ffmpeg_ohos` HAR 模块**：自带 arm64-v8a / x86_64 native 编译，HAR 约 18.5MB。
- **类型化 ArkTS API**：`FFmpegOhos.videoTranscode` / `videoPlay` / `extractMedia` / `setVolume` / `videoProbe` / `imageProbe` 等 23 个方法。
- **图片水印**：PNG/JPEG 解码、RGBA 转换、双输入 `overlay`（右下角 `x=W-w-20:y=H-h-20`）。
- **文字水印**：drawtext 支持文字、位置、字号、颜色、透明度、加粗描边。
- **分辨率控制**：`original` / `720p` / `1080p`，filter graph `buffer -> scale -> overlay -> drawtext -> format=nv12`。
- **音量增益**：0.0–2.0，PCM 乘系数并 clip；保留源声道数，避免单声道上混 -3dB。

### Fixed

- **海思两段式封装花屏**：AnnexB → MPEG-TS → FFmpeg 原生 remux → MP4，替代手写 AVCC。
- **单声道 -3dB“吞音”**：强制 mono→stereo 导致瞬态峰值 31517→22286；改为跟随源声道后恢复 31517。
- **假 zlib 桩**：OHOS 系统无 `/system/lib64/libz.so`，sysroot 仅 8.9KB 桩，PNG `avcodec_open2` 返回 `AVERROR_EXTERNAL`；交叉编译 zlib 1.3.1 并随 HAR 打包（v0.2.1 起重命名为 `libffz.so.1`）。
- **EOS drain**：滤镜发 NULL/EOS，buffersink 抽空，编码器 flush 后再 mux，修复 720p 卡在 stage=12。
- **scale filter EINVAL**：`scale=1280:720` 改为命名参数 `w=1280:h=720`。
- **Hvigor 缓存旧 libentry**：通过 `M4.6_BUILD_VER` 特征码与强清 `.cxx/build` 定位。

### Changed

- entry 的 C++ 与 `.so` 全部迁入 `ffmpeg_ohos`，entry 只保留 ArkTS UI。
- FFmpeg 增加 `png` / `mjpeg` 解码器与 `image2` demuxer，链接真 zlib（v0.2.1 起为 `libffz`）。
- release 包 8 库：avcodec / avformat / avutil / swresample / avfilter / swscale / mp3lame / ffz。

### License

- 全链路 **LGPL-2.1-or-later**，未启用 GPL / nonfree，不含 x264/x265。

## v0.1.5（2026-11-05）

### 可复现构建验证（空版本）

本次**未修改任何 C++ / 构建脚本**，只改文档与校验脚本；对 v0.1.4 源码原样重编双 ABI，
5 个 `.so` 的 sha256 与 v0.1.4 **完全一致（10/10）**：

**arm64-v8a**

```
2A3B6984793783BF979704E7B07BBB728145AF9B406901270179BA60F9DF530C  libavcodec.so.63
EDB964283A84D81F9591B71743EA2CC27F2DFD609F4027FC2838689A6AA158F4  libavformat.so.63
CB97BA8C34B3D5ADD6316479541AD2A30F6E3E8D5B2F6B0943D2F7EC557643E7  libavutil.so.61
2090EC7257951D8B3D2F0A16D1A520FA908A5511309071BAA379EE416D3878D5  libswresample.so.7
966E6195E13763A4411FD2F465506756DC945CE473D05DB6559D69FC0920A1DB  libmp3lame.so.0
```

**x86_64**

```
B5AEB3A66522885FDE4993AA328123C7825E7100F7EFC402DBFC6057D272C339  libavcodec.so.63
C6FB159A06632416DD501976A5A6E1BCC48E6AAC78AF8B0D514A0A1C1D114596  libavformat.so.63
F04EC698CD83FD818D92871F3120D3FA7206940B78C0C353B27C904EFBB1DA9D  libavutil.so.61
7C7F4795387FFDABCD379FB473471DF85D8AFA736E675FB234E3B989B63F59F4  libswresample.so.7
BC11A401217A1B4760A728748C710ECDD3BD2244558AF0A42091C4B0DD798876  libmp3lame.so.0
```

### CI / 校验强化

- `check-release.py` 删除 eac3/config.cmake 固定文案断言，改为解析 `BUILD-INFO.txt` 的
  `release_notes` 字段，必须包含当前版本 Tag。
- 新增 **CMake 消费测试**：解包后用 3 行 `CMakeLists.txt` 跑 `find_package(ffmpeg_ohos REQUIRED)`，失败即中止发布。
- 新增 `--source-only` 模式，供 CI 做源码 / 文档 / 组件白名单一致性检查。
- `.github/workflows/ci.yml`：push / PR 到 `main` 时自动运行。

### 文档

- README 增加 **ABI 稳定性承诺**：锁定 SONAME `.so.63` / `.so.61` / `.so.7`，n10 升级视为破坏性更新。

## v0.1.4（2026-11-05）

### 变更

- **可复现构建**：`build/build-ffmpeg.sh` 加入 `-ffile-prefix-map` 与 `SOURCE_DATE_EPOCH`，
  未改动的库重新构建后 sha256 保持稳定。
- `transcodeTo` / `transcodeByPath` 新增可选 `bitrateKbps`（32–512），
  默认 AAC 128 / MP3 192 / Opus 96；FLAC/WAV 忽略该参数。
- README：§2 转码封装措辞修正为 `ipod（m4a）`；CMake 集成明确包名是 `ffmpeg_ohos`（下划线）。

### 修复

- `check-release.py` 新增严格校验：包内 5 个 `.so` 的 sha256 必须与 `BUILD-INFO.txt` 记录一致。

## v0.1.3（2026-11-05）

### 新增

- 编入 **E-AC3 解码器**（`eac3`，FFmpeg 原生实现），修复部分全景声 M4A（E-AC3 音轨）无法解码。
- Release 包新增 **`ffmpeg-ohos-config.cmake`**：`find_package(ffmpeg_ohos REQUIRED)` 自动带入
  头文件、5 个 `.so`、LAME 依赖和 `-rpath-link`。
- 进程内 **硬件黑名单**：某 mime 触发 L2 运行期回退后，本进程后续直接走软解，避免反复重试。

### 变更

- **AAC ADTS profile 改为查表映射**（LC/HE/HEv2），修正 HE-AAC 硬解“创建成功但无输出”。
- **批量转码默认软解**：NAPI 转码接口明确不创建 `OH_AudioCodec` 实例，转码瓶颈在编码器。
- 文档口径修正：`libmp3lame.so.0` 明确为**强制运行时依赖**；M3 状态改为 M3.0/M3.1 已合入。
- README 增补**已知限制**：网易云「臻音全景声」等 Dolby Atmos（AC-4）m4a 不支持（FFmpeg 主线无 AC-4 解码器）。

### 修复

- AAC 硬解送 EOS 时偶发 `INVALID_VAL`，不再误触发 fallback / 硬件黑名单，避免播放尾部被截断。
- 音频流选择改为自行扫描并精确报错：`unsupported audio codec: <name> (not compiled in)`，
  并输出每条流的 `codec` / `codec_tag`，不再把“不支持的编码”误报成“没有音频流”。
- 硬解回退只统计数据路径上的失败；EOS 阶段的瞬时错误不拉黑。

## v0.1.2（2026-11-05）

### 新增

- `transcodeTo(srcFd, dstFd, format)` 的 `format` 扩展到 `flac`、`wav`（原有 `aac` / `mp3` / `opus`）。
- 新增 `transcodeByPath(srcPath, dstPath, format)`：native 层 `open()` 两个路径后复用同一条转码管线，
  ArkTS 侧不用再 `fs.openSync` 取 fd。

### 变更

- M4A 输出容器从 `mp4` 改回 **`ipod`**（movenc 的 M4A 变体），保证 `©lyr` 歌词与 iTunes 元数据兼容性。
- 转码目标采样率改为「按编码器能力选择」：AAC/MP3/Opus 固定 48 kHz；
  FLAC/WAV 跟随源采样率。新增 `supported_samplerates` 兜底——LAME 最高 48 kHz，
  源采样率更高时自动降到编码器允许的最高值并打日志，不再依赖"刚好没超"。

### 修复

- `libmp3lame.so.0` 运行时依赖警告写进 `CMakeLists.txt` 与 README：
  必须与 4 个 FFmpeg 动态库一起放进 `libs/<abi>/`，否则 `libavcodec.so` 的 DT_NEEDED 解析失败。

## v0.1.1（2026-11-04）

### 新增

- 转码链路：AAC（mp4/ipod）、MP3（libmp3lame）、Opus（原生实验性编码器）。
- LAME 3.100 交叉编译产物 `libmp3lame.so.0`，作为第 5 个发布库。
- Demo 三个转码按钮，转码后自动播放。

### 变更

- 解码器白名单补 `mp3`、`mp3float`、`pcm_s24le`、`pcm_s32le`；
  编码器补 `alac`、`pcm_s24le`；muxer 补 `ipod`、`adts`、`ogg`、`opus`。
- `check-release.py` 增加「组件 `=yes` + 包里 5 个库 + README 里 `.so` 数量与包名」硬校验。

### Breaking Changes —— 移除 libavfilter

v0.1.1 起**彻底删除 `libavfilter`**（库、头文件、`include/libavfilter/` 目录都不再随包发布）：

- 不要 `#include <libavfilter/avfilter.h>`，链接时会找不到符号；
- 不要加 `ff_avfilter` 的 IMPORTED 目标；
- 需要滤镜请自行在构建时打开 `--enable-avfilter` 并重新编译，或引入其它方案。

FFmpeg 其余 4 个库（avcodec / avformat / avutil / swresample）的接口不变。

## v0.1.0（2026-11-04）

- 首个 Alpha 版本：FFmpeg n9.0 交叉编译（arm64-v8a / x86_64，16 KB 页对齐，LGPL-2.1）。
- M1 整文件解码（与桌面逐字节对拍）、M2 OHAudio 播放链路（文件选择器 + fd 直读 + 大文件）。
