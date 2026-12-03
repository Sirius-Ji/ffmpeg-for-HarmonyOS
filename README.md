# ffmpeg-for-HarmonyOS

> v1.0.2 保留 x86_64 编译产物与符号校验；2026-12-03 已在 HarmonyOS 6.0/API20 x86_64 模拟器实测，探针/音频转码/字幕提取/GIF 通过，但 `h264_ohcodec` 视频编码器 open 失败（`failed=5`），x86 视频转码未通过。

> **v1.0.2 · M5.2 单一源构建**
>
> 同时提供 ArkTS HAR（`ffmpeg_ohos-v1.0.2.har`）和 C++ ZIP SDK
> （`ffmpeg-ohos-sdk-v1.0.2.zip`，含 include/lib/CMake/BUILD-INFO/LICENSES）。
> 全量强清重链，HAR 与 ZIP 均来自同一份 `prebuilt/<abi>` 字节。
> 视频硬解、零拷贝渲染、文字/图片水印、音视频多格式转码均已真机验证。
> **1.x 兼容承诺**：ArkTS 公共 API（`FFmpegOhos` 的静态方法 + 导出类型）在 1.x 周期内保持向后兼容；废弃项将先标记 `@deprecated` 并保留至少一个 minor 周期；破坏性变更将升至 2.0。底层 SONAME 维持 `.so.63` 等不变。

## Quick Start（HAR）

```json5
// entry/oh-package.json5
"dependencies": {
  "@sirius/ffmpeg_ohos": "file:../ffmpeg_ohos"
}
```

```ts
import { FFmpegOhos } from '@sirius/ffmpeg_ohos';

// 文字 + 图片水印转码
FFmpegOhos.videoTranscode(
  srcPath, dstPath,
  `watermark|FFmpeg-ohos|top-left|48|white|${fontPath}|100|0`,
  '1080p', 1.0, logoPath
);
```

```ts
FFmpegOhos.videoTranscode(
  srcPath, dstPath,
  `watermark|字幕测试|center|48|white|${fontPath}|100|1`,
  '720p', 1.0, '', JSON.stringify({
    trimStart: 5, trimEnd: 15,
    cropW: 640, cropH: 480,
    speed: 1.25, atempo: 1.25,
    subtitlePath: `${filesDir}/subs.srt`,
    fontsDir: filesDir
  } as TranscodeOptions)
);
```

`optionsJson` 字段（camelCase，C++ 同时兼容 `fontsdir` 旧写法）：
`trimStart/trimEnd/cropW/cropH/cropX/cropY/brightness/contrast/saturation/temperature/speed/atempo/textX/textY/imageX/imageY/rotate/pipPath/pipEnableStart/pipEnableEnd/pipX/pipY/subtitlePath/fontsDir/subtitleStyle`

`subtitleTimebase` 可选 `"source"`（默认，字幕按原片时间）或 `"output"`（按输出时间）；source 模式支持 SRT/ASS，WebVTT 在 source 下会跳过字幕并打 WARN。`subtitleTempDir` 建议传 App 的 `cacheDir`，用于保存自动换算后的临时字幕。

| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `subtitlePath` | string | 空 | 字幕文件路径 |
| `fontsDir` | string | 空 | 字体目录，兼容 `fontsdir` |
| `subtitleStyle` | string | 空 | `force_style` 内容 |
| `subtitleTimebase` | string | `source` | `source` 按原片时间，`output` 按输出时间 |
| `subtitleTempDir` | string | 空 | 临时字幕目录，建议 `cacheDir` |
在 source 时间轴模式下，经过 trim 和 speed 换算后，PTS 小于 0 的字幕条目将被直接丢弃，以防止 libass 渲染异常。

HAR 与 per-ABI ZIP 使用同一份 `prebuilt/<abi>` 字节；没有单独 strip。

HAR 自带 `libentry.so` 与 FFmpeg 动态库，无需在 entry 再配置 `externalNativeOptions`。


> **ABI 稳定性承诺：** 本库锁定 SONAME 为 `.so.63`（avcodec/avformat）、
> `.so.61`（avutil）、`.so.7`（swresample）、`.so.12`（avfilter）、
> `.so.10`（swscale）、`.so.0`（mp3lame）、`.so.1`（libffz）。
> 任一 SONAME 变更视为**破坏性更新**，需升级 major 版本；升级 FFmpeg
> n10 或 zlib 主版本时必须重新核对整条 NEEDED 链。

## 🚀 v1.0.1 更新亮点

- libass 字幕：SRT / ASS / WebVTT，`subtitlePath/fontsDir` + `fontsdir` + `force_style`。
- VideoPlan 视频链：trim/crop/color、任意坐标水印、图片旋转、2–6s PiP。
- 音频滤镜图：atrim/atempo/afreqshift/aecho/volume/alimiter。
- 1.25x/0.5x 输出时间轴映射；硬编 filter/encoder 帧数监控。
- 字幕缺失/字体缺失降级；FriBidi relink 对象、源码与许可证入包。

## 🚀 v0.1.5 更新亮点

- **空版本可复现证明**：不改任何 C++ / 构建脚本，双 ABI 重新编译，**10 个 .so 哈希与 v0.1.4 完全一致**
  （明细见 [CHANGELOG.md](CHANGELOG.md)）。
- **CI 断言去化石**：`check-release.py` 不再检查固定的 eac3/config 文案，
  改为解析 `BUILD-INFO.txt` 的 `release_notes` 字段，必须包含当前版本 Tag。
- **CMake 消费测试**：打包后自动解包、用一个 3 行 `CMakeLists.txt` 跑 `find_package(ffmpeg_ohos REQUIRED)`，
  失败即中止发布（连字符/下划线写错会被当场拦下）。
- **真实 CI 上线**：`.github/workflows/ci.yml` 在 push 到 `main` 时跑源码一致性检查。

## 🚀 v0.1.4 更新亮点（历史）

- **可复现构建**：交叉编译加入 `-ffile-prefix-map` 与 `SOURCE_DATE_EPOCH`，
  未改动的库（avformat/avutil/swresample）重新构建后 **sha256 保持不变**。
- **CI 强化**：`check-release.py` 会把包内 5 个 `.so` 的 sha256 与 `BUILD-INFO.txt` 逐一对拍，不一致直接失败。
- **转码码率可调**：`transcodeTo` / `transcodeByPath` 新增可选 `bitrateKbps`（32–512），默认 AAC 128 / MP3 192 / Opus 96。
- **文档修正**：转码封装措辞统一为 `ipod（m4a）`；CMake 集成强调包名是 `ffmpeg_ohos`（下划线）。

## 🚀 v0.1.3 更新亮点（历史）

- **新增 E-AC3 解码**：`eac3` 原生解码器编入白名单，解决部分全景声 M4A（E-AC3 音轨）无法解码的问题。
- **CMake Config 随包发布**：Release 包内含 `ffmpeg-ohos-config.cmake`，`find_package(ffmpeg_ohos REQUIRED)`
  自动带入头文件、5 个 `.so`、LAME 依赖和 `-rpath-link`。
- **硬解稳定性**：新增进程内按 mime 的硬件黑名单（某 mime 触发 L2 回退后本进程不再重试）；
  ADTS profile 改为查表映射，修正 HE-AAC / HEv2 的“创建成功但无输出”。
- **文档口径修正**：`libmp3lame.so.0` 明确为**强制运行时依赖**；批量转码默认走软解。

## 🚀 v0.1.1 更新亮点（历史）

- **全新转码能力**：打通底层转码链路，支持输出 **AAC**、**MP3** 和 **Opus** 三种主流音频格式。
- **引入 LAME 引擎**：为了解决 FFmpeg 无原生 MP3 编码器的问题，已成功交叉编译并集成 `libmp3lame.so.0`。
- **Demo 交互升级**：应用内新增三个转码测试按钮，支持一键“解码→重采样→编码→封装”，并在转码后自动播放，真机实测三种格式全部完美运行。
- **细节修复**：补全 `mp3`、`pcm_s24le` 等解码器白名单；加入 `libavfilter`/`libswscale` 支持 `drawtext`、`overlay`、`scale`。

可开箱即用的面向 **OpenHarmony / HarmonyOS NEXT** 的纯血鸿蒙 FFmpeg 音视频基础库（**基座**）。
目标不是toC的播放器 App，而是面向鸿蒙开发者的能被直接集成的三方库，最终进入 OpenHarmony 供应链（TPC / [tpc_c_cplusplus](https://gitee.com/openharmony-sig/tpc_c_cplusplus)）。

- 上游：FFmpeg `n9.0`（commit `d32b387`），交叉编译到 `aarch64-linux-ohos` / `x86_64-linux-ohos`
- 产物：带 SONAME 的动态库 + 完整头文件，**8 个 `.so`**（6 个 FFmpeg：avcodec/avformat/avutil/swresample/avfilter/swscale + `libmp3lame` + `libffz`），
  CMake 集成成本 `64 KB` 级别（8 个 IMPORTED 目标，`libffz` 是重命名后的 zlib）
- 滤镜/缩放运行时：`libavfilter.so.12`、`libswscale.so.10`（drawtext / overlay / scale）
- zlib 运行时：`libffz.so.1`（SONAME 已重命名，避免与宿主 zlib 冲突）
- 许可：**LGPL-2.1-or-later**（未启用 GPL / nonfree），见 [NOTICE.md](NOTICE.md)
- 状态：M0 交叉编译 ✅、M1 真机解码 ✅、M2 播放链路真机验证 ✅、v0.1.1 转码能力 ✅、**M3.0/M3.1 平台硬解已合入** ✅

> 仓库里的 `harmony/` 只是**验证载体**（一个只有 Play/Stop 的空白页），不是产品。库的价值在 `prebuilt/` 的产物和 `build/` 的构建脚本。

---

## 1. 能力边界

| 能力 | 状态 | 说明 |
| --- | --- | --- |
| 容器解封装 | ✅ | `mov/mp4/m4a`、`matroska`、`ogg`、`flac`、`ape`、`dsf`、`wav`、`mp3`、`aac(ADTS)`、`tta`、`wv`、`caf`、`asf` |
| 音频软解 | ✅ | `aac` `alac` `ape` `ac3` `eac3` `dca(DTS)` `flac` `mp3` `opus` `pcm_s16le` `wmav2`，统一输出 S16 交错 |
| 音频编码 | ✅ | `aac` / `alac` / `flac` / `mp3`（libmp3lame）/ `opus` / `pcm_s16le` / `pcm_s24le` |
| 容器封装 | ✅ | `mp4` / `mov` / `ipod`（M4A 兼容性最好） / `mp3` / `flac` / `wav` / `matroska` / `adts` / `ogg` / `opus` |
| 重采样 / 声道归一 | ✅ | `libswresample`，任意输入 → 指定采样率/声道（默认 48 kHz / 2ch） |
| 音频播放输出 | ✅ | `OHAudio`（数据写入回调）；demo 支持系统文件选择器选歌、fd 直读、48 kHz / 2ch / S16 输出，含解码耗时 / CPU / RSS 日志 |
| 视频硬解封装 | ✅（编译进） | `h264_oh` / `hevc_oh`，走 `--enable-ohcodec`；需要调用方提供 surface，demo 未接 |
| 音频硬解（平台解码器） | ✅ M3.0/M3.1 | `OH_AudioCodec` 同步模式：AAC / MP3 / FLAC；L0 能力过滤 + L1/L2 回退 + 熔断/黑名单 |
| 视频软解 / 视频编码 | ❌ | 未编入；本库是**音频**基座，不碰视频编解码 |
| 网络协议 | ✅ | `file,tcp,udp,http,rtmp`；HLS/DASH/RTSP/pipe 不支持，无 TLS |
| 字幕 / 加密 / DRM | ❌ | 未编入 |

**定位**：音频**解码播放基座 + 基础转码能力**——能解、能放、能转（转封装、音频转码），
配合鸿蒙原生应用做本地播放、格式转换、提取/重编码音轨。**不做**视频编码、不做播放器业务。

**明确不做的：UI、播放器状态机之外任何业务封装、命令行工具**（OpenHarmony 也不允许 app fork+exec）。

---

## 2. 集成到现有工程（CMake）

从 Release 下载对应 ABI 的包，解压到工程的 `third_party/ffmpeg-ohos/<abi>/`：

| Release 包 | 解压到 |
| --- | --- |
| `ffmpeg-n9.0-ohos-arm64-v8a.zip` | `third_party/ffmpeg-ohos/arm64-v8a/` |
| `ffmpeg-n9.0-ohos-x86_64.zip` | `third_party/ffmpeg-ohos/x86_64/` |

解压后每个目录里是 `include/` 和 `lib/`（**5 个带 SONAME 的 `.so`**：4 个 FFmpeg + `libmp3lame`），
以及 `lib/cmake/ffmpeg_ohos/ffmpeg-ohos-config.cmake`。

**方式 A（v0.1.3+ 推荐）**：直接用随包发布的 CMake Config：

> ⚠️ **包名是 `ffmpeg_ohos`（下划线），不是 `ffmpeg-ohos`（连字符）。**
> 必须写 `find_package(ffmpeg_ohos REQUIRED)` 才能生效；连字符写法会直接报找不到包。

```cmake
list(APPEND CMAKE_PREFIX_PATH ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-ohos/${OHOS_ARCH})
find_package(ffmpeg_ohos REQUIRED)
target_link_libraries(entry PRIVATE ffmpeg_ohos::ffmpeg)
```

include 路径、5 个 `.so`（含 `libmp3lame.so.0`）和 `-rpath-link` 都由 config 自动处理。

**方式 B（手动）**：

```cmake
set(FF_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-ohos/${OHOS_ARCH})

# 四个 IMPORTED 目标。注意 IMPORTED_LOCATION 必须写带大版本号的文件名，
# 这样 DT_NEEDED 才是 libavcodec.so.63，和运行时目录里的文件名对得上。
add_library(ff_avcodec SHARED IMPORTED)
set_target_properties(ff_avcodec PROPERTIES
    IMPORTED_LOCATION ${FF_DIR}/lib/libavcodec.so.63
    INTERFACE_INCLUDE_DIRECTORIES ${FF_DIR}/include)

add_library(ff_avformat SHARED IMPORTED)
set_target_properties(ff_avformat PROPERTIES
    IMPORTED_LOCATION ${FF_DIR}/lib/libavformat.so.63
    INTERFACE_INCLUDE_DIRECTORIES ${FF_DIR}/include)

add_library(ff_avutil SHARED IMPORTED)
set_target_properties(ff_avutil PROPERTIES
    IMPORTED_LOCATION ${FF_DIR}/lib/libavutil.so.61
    INTERFACE_INCLUDE_DIRECTORIES ${FF_DIR}/include)

add_library(ff_swresample SHARED IMPORTED)
set_target_properties(ff_swresample PROPERTIES
    IMPORTED_LOCATION ${FF_DIR}/lib/libswresample.so.7
    INTERFACE_INCLUDE_DIRECTORIES ${FF_DIR}/include)

target_link_libraries(entry PRIVATE
    ff_avformat ff_avcodec ff_avutil ff_swresample)
target_link_options(entry PRIVATE "-Wl,-rpath-link,${FF_DIR}/lib")
```

打包时把同名 `.so` 放进 HAP 的 `libs/<abi>/`（`build-profile.json5` 的 `abiFilters` 记得列两个 ABI）：

```
entry/libs/arm64-v8a/libavcodec.so.63
entry/libs/arm64-v8a/libavformat.so.63
entry/libs/arm64-v8a/libavutil.so.61
entry/libs/arm64-v8a/libswresample.so.7
entry/libs/arm64-v8a/libmp3lame.so.0      # 强制依赖：缺了它整个 NAPI 模块都起不来
```

> ⚠️ **`libmp3lame.so.0` 是硬依赖，不是可选项。**
> `libavcodec.so.63` 的 `DT_NEEDED` 里写着它，只要漏掉这一个文件，`libavcodec` 就加载失败，
> 整个 NAPI 模块初始化会直接崩（不是"MP3 转码不可用"，是**整个库都用不了**）。
> 关掉 MP3 编码重新编译 FFmpeg 才能不带它；否则必须和 4 个 FFmpeg 库放在同一目录。
> 用 `build/install-into-hap.sh` 同步可以避免手动漏拷。

**三条硬性约束**（踩过的坑，别重犯）：

1. 文件名必须带大版本号（`libavcodec.so.63`），改成 `libavcodec.so` 会加载失败——`SONAME` 是前者。
2. `libc++_shared.so` **不再随 HAR/SDK 发布**，由宿主 App 用自身 NDK 版本提供，避免 ABI 冲突。
3. `libz` 已重命名为 `libffz.so.1`（SONAME `libffz.so.1`），`libavcodec.so.63` 的 NEEDED 指向它。
4. 库是 **16 KB 页对齐**（`PT_LOAD align = 0x4000`），别用老工具链重链成 4 KB。

> **v0.2.1 说明**：`libavfilter` 已随包发布，旧版“彻底移除”说明作废；
> C++ 集成请使用 ZIP SDK 的 `include/`、`lib/<abi>/` 和示例 `CMakeLists.txt`。

C++ 侧的参考实现（解封装 → 软解 → 重采样 → OHAudio 播放）在
[`harmony/entry/src/main/cpp/decoder.cpp`](harmony/entry/src/main/cpp/decoder.cpp) 和
[`audio_player.cpp`](harmony/entry/src/main/cpp/audio_player.cpp)，可以直接抄。

转码侧在 [`transcoder.cpp`](harmony/entry/src/main/cpp/transcoder.cpp)：解封装 → 软解 →
重采样到 48 kHz/2ch → **AAC 编码** → **ipod（m4a）封装**，全程走 fd，不落临时文件。

> **批量转码默认走软解**：NAPI 转码接口不会创建 `OH_AudioCodec` 实例。
> 系统硬解实例有上限，且转码瓶颈在编码，硬解只会增加不稳定性；需要硬解请在播放链路使用。

```ts
const inFile = fs.openSync(src, fs.OpenMode.READ_ONLY);
const outFile = fs.openSync(dst, fs.OpenMode.CREATE | fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
const res = native.transcodeTo(inFile.fd, outFile.fd, 'aac', 192);  // 可选 bitrateKbps；省略用默认
// 等价旧接口：native.transcodeToAac(inFile.fd, outFile.fd) → { ok, data }
fs.closeSync(inFile);
fs.closeSync(outFile);
```

`bitrateKbps` 可选，范围 32–512：AAC 默认 128、MP3 192、Opus 96；FLAC/WAV 忽略该参数。

demo 里有五个转码按钮（**AAC / MP3 / Opus / FLAC / WAV**）和一个**路径 API** 按钮，
会把内置 `play.m4a` 转成 `filesDir/transcoded.{m4a,mp3,opus,flac,wav}` 并直接播放结果；
路径按钮走 `transcodeByPath()`，由 native 层直接打开两个文件，不经过 ArkTS 的 fd。

> LAME 交叉编译、三种编码器帧长差异、`avcodec_get_supported_config` 这些坑，
> 完整记录在 [docs/06-transcode.md](docs/06-transcode.md)。

---

## 3. 参考播放器（demo 实现，不属于库本体）

`harmony/` 里的播放器是**参考实现**，用来证明这套库能出声，不是产品接口：

```
系统文件选择器 (DocumentViewPicker)
   └─ URI → fs.openSync(uri) → fd
        └─ playerOpenFd(fd)  // native 内部 dup，ArkTS 立刻 close 自己的 fd
             └─ 解码线程 + 2 秒环形缓冲(384KB) + OHAudio 写回调
                  ├─ 预填 200ms 才 Start 渲染器（消掉启动欠载）
                  ├─ EOF 且缓冲空 → 回调返回 0，位置不再推进
                  └─ 每 2 秒打一行 [player] perf
```

性能日志长这样（HiLog，tag `FFM1`；下面数字是示例，实测值随设备和文件变化）：

```
I FFM1 : [player] perf decode_avg=0.003ms/frame calls=312 cpu=18% rss=48213KB ring=180KB written=12288KB
```

> 48 kHz 输出的实时预算是 **20.8 µs/帧**（1/48000 秒）。0.003 ms ≈ 3 µs，
> 相当于只吃掉约 15% 的单核实时预算——192 kHz 源经 4:1 重采样之后，性能冗余依然很大。

`playerStatus()` 返回的 JSON 里可直接读这些量：

| 字段 | 含义 |
| --- | --- |
| `positionMs` / `audioMs` | 播放时钟（`GetFramesWritten`） / 真实音频推进（不含补的静音） |
| `underflow` / `gaps` | 系统欠载计数 / 我们补静音的次数 |
| `decodeAvgUs` / `decodeCalls` | 平均每帧解码耗时（微秒） / 解码调用次数 |
| `cpuPercent` / `rssKb` | 进程 CPU 占比 / 常驻内存 |
| `pcmHash` / `pcmPeak` | 自检哈希与峰值（仅内置样例） |

---

## 4. 从源码构建

前置：Windows + DevEco Studio（自带 NDK/clang/CMake）+ MSYS2（`make`、`bash`）。

> 首次克隆项目后，请复制 `harmony/build-profile.json5.example` 为 `harmony/build-profile.json5`，并在 DevEco 中配置你自己的签名。

```bash
# 1) 拉 FFmpeg 源码（n9.0）
git -c http.sslBackend=openssl clone --depth 1 --branch n9.0 \
    https://gitee.com/mirrors/ffmpeg.git third_party/ffmpeg

# 2) 交叉编译两套 ABI（配置见 build/build-ffmpeg.sh）
bash build/build-ffmpeg.sh all

# 3) 校验产物（ABI / SONAME / 许可开关）
bash build/verify-artifacts.sh

# 4) 生成 Release 资源包
python build/make-release.py
# → dist/release/ffmpeg-n9.0-ohos-{arm64-v8a,x86_64}.zip + SHA256SUMS.txt
```

产物布局：

```
prebuilt/<abi>/
├── include/lib{avcodec,avformat,avutil,swresample}/ + include/lame/   # 头文件
└── lib/libavcodec.so.63  libavformat.so.63  libavutil.so.61  libswresample.so.7  libmp3lame.so.0
```

---

## 5. 许可证与合规

- FFmpeg 以 **LGPL-2.1-or-later** 分发；本项目编译时未开 `--enable-gpl` / `--enable-nonfree` / `--enable-version3`，
  产物里没有 x264/x265 等 GPL 组件。`configure` 输出可自证：`License: LGPL version 2.1 or later`。
- 产物是**动态库**，应用动态链接即可满足 LGPL-2.1 §6(b) 的"共享库机制"路径；闭源商用不需要公开自己的代码。
- 分发二进制时请附上 [LICENSES/FFmpeg-LGPL-2.1.txt](LICENSES/FFmpeg-LGPL-2.1.txt) 与 [NOTICE.md](NOTICE.md)，并提供 FFmpeg 源码获取方式。
- **专利与许可分开算**：AAC / MP3 / Opus 等编解码专利池授权与 LGPL 无关，商用请自行评估。
- `libmp3lame`（LAME 3.100）同样是 **LGPL-2.1**，以动态库形式随包发布，源码获取方式见 [NOTICE.md](NOTICE.md)。

---

## 6. 版本与路线图

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| M0 | FFmpeg n9.0 交叉编译到 ohos，双 ABI，16 KB 页对齐，LGPL 配置 | ✅ |
| M1 | NAPI 打通 open → read → decode（整文件解到 WAV，与桌面逐字节对拍） | ✅ 真机验证 |
| M2 | 流式解码 + 环形缓冲 + `OH_AudioRenderer` 出声（Play/Stop） | ✅ 真机验证 |
| M3 | `OH_AudioCodec` 同步模式做主力解码，FFmpeg 退为兜底 | ✅ M3.0/M3.1 已合入（AAC/MP3/FLAC） |
| M4 | 按 TPC 规范补齐 `HPKBUILD` / `README.OpenSource` / CI，提交 tpc_c_cplusplus | ⏳ |

---

## 7. 目录结构

```
build/          # 构建脚本：交叉编译、产物校验、符号审计、Release 打包
docs/           # 侦察报告 / 构建实录 / M1 验证记录
prebuilt/       # 交叉编译产物（gitignore，走 Release 分发）
harmony/        # DevEco 验证工程（只有 Play/Stop 和一个自检按钮）
test/           # 桌面参考 PCM 与对拍脚本
LICENSES/       # 第三方许可证全文
```

---

## 9. 网络与安全声明

### 为什么我们不引入 TLS

为了保持基座的轻量与 LGPL 合规（避免引入 Apache-2.0 协议的 OpenSSL），本库刻意不内置 TLS。
如果需要 HTTPS，请使用 `openUrlWithCustomIo` 配合 ArkTS 层的安全网络模块：由 ArkTS 负责 TLS、
鉴权、证书校验和重试，再把解密后的字节通过 `feedNetworkData` 喂给 C++ 的环形缓冲。

这不是能力缺失，而是明确的责任边界：TLS 在应用层，FFmpeg 只负责解封装和解码。

### feedNetworkData 契约

- 环形缓冲固定 **4 MB**；
- `feedNetworkData` 在缓冲满时会**阻塞等待**，不是静默丢弃；
- 调用方应在独立线程/任务中喂数据，不能阻塞 UI 线程；
- 空 `Uint8Array` 表示 EOF，只应在最后一块之后发送；
- `stopNetworkStream` 会唤醒阻塞中的 read，并返回 `AVERROR_EXIT`；
- stop 后可以重新调用 `openUrlWithCustomIo` 开始新会话；旧 ring 不再复用。

### RTMP 明文警告

`rtmp://` 没有 TLS，推流地址和鉴权 key 在不可信网络中可能被窃听。不要在公共 Wi-Fi、
不可信代理或不可信 DNS 环境下使用带密钥的 RTMP；需要安全传输时，应使用应用层隧道或
迁移到 TLS 方案。

## 8. 已知限制

- **Surface zero-copy 播放已知限制**：某些鸿蒙设备在 Surface 模式（`RenderOutputBuffer` / `RenderOutputBufferAtTime`）下会卡在首帧。
  已排除双重 `FreeOutputBuffer`、时间戳归零和 PTS 不连续；本设备实测仍不复现连续画面。
  因此 `videoPlay()` 默认强制走 `bufferMode=true`（CPU NV12 拷贝 + `FlushBuffer`），并打印
  `Surface zero-copy playback is unstable on this device, falling back to bufferMode.`；需要零拷贝的场景请等待后续设备验证。
- 只支持 **file / fd 输入**；v0.4 起额外支持明文 `http://` 输入（无 TLS，见下一条）。
- 播放器是**单实例**、**无 seek**（大文件只能从头播）、无后台播放；暂停用 `OH_AudioRenderer_Pause`。
- HTTP 只开启 `file,tcp,udp,http,rtmp`，**不引入 TLS/SSL**；`https://` 不支持。网络超时/重试仍是后续工作。
- **HTTP 实时转码已知边界**：部分简单 HTTP 服务（如 `python -m http.server`）在 `avformat_find_stream_info`
  探测阶段会被读到尾部并断开；实测会出现 `av_read_frame=-1094995529`（`AVERROR_INVALIDDATA`）或 EIO。
  移动端对网络流实时转码不稳定，建议**先下载到本地沙盒，再走本地转码**；该错误码已记录为已知边界。
- **pipe/FIFO 已知边界**：命名 FIFO 在应用沙箱中测试会阻塞，无法稳定建立读写端；正式构建**不启用 `pipe` 协议**，
  只保留现有 fd 直读。需要流式输入时优先使用自定义 AVIO ring 或本地沙盒文件。
- **x86_64 运行验收边界**：2026-12-03 已在 HarmonyOS 6.0.0 (API 20) x86_64 模拟器实测。探针、音频转码、字幕提取、GIF 导出通过；但 `h264_ohcodec` 视频编码器 open 失败（`stage=5`，`decoded=0`），因此所有 H.264 视频转码/水印/PiP/字幕渲染/AVI/RTMP 编码路径在 x86 上未通过。详细日志见 `docs/14-x86_64-regression.md`。当前版本仅提供 arm64-v8a 的视频编码真机验收证据。
- **仓库历史提示**：早期提交包含大型测试素材（单个 ProRes 约 54MB，累计约 137MB），克隆时可能较慢，但不影响核心代码和产物构建；这些大文件已停止继续跟踪，详见 HANDOFF 的历史处理章节。
- **feedNetworkData 返回契约**：返回 `data` 为 `{"accepted":N,"full":bool}`；ring 满时调用会阻塞等待，
  `full=true` 表示本次喂入曾触发满缓冲；stop 后旧 ring 不复用，重新 open 才能开始新会话。
- 视频渲染支持 `videoPlay(path, surfaceId, bufferMode?, cropMode?)`：默认 **FIT 留黑边**，
  `cropMode=true` 为 **CROP 裁剪铺满**；当前为规避 Surface 卡首帧，NAPI 层强制 `bufferMode=true`。
- 44.1 kHz 源会重采样到 48 kHz（OHAudio 输出固定），需要位真还原请用 M1 的整文件解码接口。
- **MP3 编码走 libmp3lame 3.100**（LGPL-2.1，动态库已随包发布），不是 FFmpeg 原生实现。
- **Opus 编码是 FFmpeg 原生实验性实现**：调用 `avcodec_open2` 前必须设
  `avctx->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL`，且只支持 48 kHz / 2ch。
  帧长对齐到 960（20 ms）；我们的转码器按 `enc->frame_size` 切片，不写死。
- **部分海思芯片 H.264 B 帧解码会丢 2–3 帧**：30 秒 24fps 原始 B 帧片实测 721 个包只吐 719 帧；
  Surface 同步、Surface 异步、**Buffer 输出 + CPU 渲染** 三种模式均复现，`renderFail=0` 也补不回来，
  因此不是 Surface 绑定问题，而是解码器核心丢帧。`bufferMode` 仅用于对比/诊断，不能修复；
  严格帧对齐需厂商修复或改用 FFmpeg 软解。`videoProbe()` 会返回
  `surfaceBFrameRisk=true` / `knownIssue=hisi-bframe-drop` 标记。
- 视频渲染支持 `videoPlay(path, surfaceId, bufferMode?, cropMode?)`：默认 **FIT 留黑边**，
  `cropMode=true` 为 **CROP 裁剪铺满**；`bufferMode=true` 走 CPU NV12 上屏（诊断/帧对齐对比用）。
- **Dolby Atmos（AC-4）m4a 不支持**：网易云「臻音全景声」这类文件，NCM 解密只去掉外层封装，
  内层是 AC-4 / 专有 DRM 音轨；FFmpeg 主线**没有 AC-4 解码器**，mov 解封装器也无法识别其 sample entry。
  打开会报 `unsupported audio codec: none (not compiled in)`（`codec_id=0`，可看 `tag=0x...` 日志确认封装）。
  支持的 Dolby 格式只有 **AC-3 / E-AC3**（`ac3` / `eac3` 已编入）；需要播放请先用官方工具转成 AAC / E-AC3。
- 视频只编了硬解封装（`h264_oh` / `hevc_oh`），**没有视频编码、也没有视频软解**。
- **外部 URI / 云盘 I/O**：受限于系统的底层 I/O 机制，直接读取外部云盘或未下载完的虚拟文件 URI 时，
  若发生内核级阻塞，底层会在 **1.5 秒超时后 detach 该解码线程**（泄漏一个线程，App 不会 ANR）。
  **建议集成方在应用层（ArkTS）先把网络文件下载到本地沙箱，再把本地路径传给基座解码/转码**
  ——demo 的"选歌播放"现在就是这么做的（带复制进度条）。
- 大文件建议先拷贝到应用沙箱再 `playerOpen(path)`；`playerOpenFd` 仍然可用，但只适合**本地真实文件**的 fd。

- **奇数宽高自动向下取偶**：YUV420 编码要求偶数宽高，original 模式下 853×480 会输出 852×480；这是行业标准妥协，人眼无差异。
