// player* 返回结构化结果：用 ok 判断成败，不要把 data 当 JSON 嗅探
export interface NapiResult {
  ok: boolean;
  data: string;
  warnings?: string[];
}

export interface ExtractSubtitleOptions {
  trackIndex?: number;
  format?: 'srt' | 'ass';
}

export interface FeedResult {
  ok: boolean;
  accepted: number;
  full: boolean;
}

export interface TranscodeOptions {
  trimStart?: number;
  trimEnd?: number;
  cropW?: number;
  cropH?: number;
  cropX?: number;
  cropY?: number;
  brightness?: number;
  contrast?: number;
  saturation?: number;
  temperature?: number;
  speed?: number;
  atempo?: number;
  textX?: string;
  textY?: string;
  imageX?: string;
  imageY?: string;
  rotate?: number;
  pipPath?: string;
  pipEnableStart?: number;
  pipEnableEnd?: number;
  pipX?: string;
  pipY?: string;
  subtitlePath?: string;
  fontsDir?: string;
  subtitleStyle?: string;
  subtitleTimebase?: 'source' | 'output';
  subtitleTempDir?: string;
}

declare const native: {
  // M1：整文件自检（返回 JSON 字符串）
  probe: (path: string) => string;
  readPackets: (path: string) => string;
  decodeToWav: (path: string, wavPath: string) => string;
  // M2：播放器（单实例）
  playerOpen: (path: string) => NapiResult;
  playerOpenFd: (fd: number) => NapiResult;
  playerPlay: () => NapiResult;
  playerPause: () => NapiResult;
  playerStop: () => NapiResult;
  playerStatus: () => NapiResult;
  playerRelease: () => NapiResult;
  // 转码示例：srcFd 解出的第一条音轨 → AAC(ipod/m4a) 写入 dstFd
  transcodeToAac: (srcFd: number, dstFd: number) => NapiResult;
  // 通用转码：format 支持 "aac" / "mp3" / "opus" / "flac" / "wav"
  // bitrateKbps 可选：压缩编码 32–512，省略则用默认（AAC 128 / MP3 192 / Opus 96）；flac/wav 忽略
  // 批量转码默认软解：底层不会创建 OH_AudioCodec 实例（硬解实例有上限，转码瓶颈在编码器）
  transcodeTo: (srcFd: number, dstFd: number, format: string, bitrateKbps?: number) => NapiResult;
  // 走路径的转码：native 侧直接 open 两个文件，省掉 ArkTS 取 fd
  transcodeByPath: (srcPath: string, dstPath: string, format: string, bitrateKbps?: number) => NapiResult;
  // M3.0 探针：查系统硬解对 AAC/MP3/FLAC 的能力
  hardwareProbe: () => NapiResult;
  capabilityReport: () => NapiResult;
  // M4.0 探针：查系统硬解对 H.264/H.265 的能力、最大分辨率与可创建性
  videoProbe: () => NapiResult;
  // M4.1：把本地 H.264 mp4 解到 XComponent 的 surface（surfaceId 来自 XComponentController）
  videoPlay: (path: string, surfaceId: string, bufferMode?: boolean, cropMode?: boolean) => NapiResult;
  extractSubtitle: (srcPath: string, dstPath: string, optionsJson?: string) => NapiResult;
  openUrlWithCustomIo: (dummyUrl: string, dstPath?: string) => NapiResult;
  feedNetworkData: (data: Uint8Array) => FeedResult;
  stopNetworkStream: () => NapiResult;
  networkStreamStatus: () => NapiResult;
  pushStream: (srcPath: string, rtmpUrl: string) => NapiResult;
  stopPush: () => NapiResult;
  pushStatus: () => NapiResult;
  videoStop: () => NapiResult;
  videoTranscodeToMp4: (srcPath: string, dstPath: string, format?: string) => NapiResult;
  videoTranscode: (srcPath: string, dstPath: string, format?: string, resolution?: string, volume?: number, imagePath?: string, optionsJson?: string) => NapiResult;
  imageProbe: (path: string) => NapiResult;
  extractMedia: (srcPath: string, dstPath: string, type: string) => NapiResult;
  videoTranscodeStatus: () => NapiResult;
  setVolume: (volume: number) => NapiResult;
  // M3.1 硬解开关（A/B 对比用），影响下一次 Open
  decoderSetHardware: (on: boolean) => NapiResult;
};

export default native;
