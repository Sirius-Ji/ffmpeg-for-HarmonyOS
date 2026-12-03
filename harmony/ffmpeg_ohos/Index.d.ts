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

/** Flat JSON options accepted by videoTranscode's 7th argument. */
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

export declare class FFmpegOhos {
  static videoTranscode(srcPath: string, dstPath: string, format?: string,
    resolution?: string, volume?: number, imagePath?: string, optionsJson?: string): NapiResult;
  static videoPlay(path: string, surfaceId: string, bufferMode?: boolean, cropMode?: boolean): NapiResult;
  static extractSubtitle(srcPath: string, dstPath: string, options?: ExtractSubtitleOptions): NapiResult;
  static openUrlWithCustomIo(dummyUrl: string, dstPath?: string): NapiResult;
  static feedNetworkData(data: Uint8Array): FeedResult;
  static stopNetworkStream(): NapiResult;
  static networkStreamStatus(): NapiResult;
  static pushStream(srcPath: string, rtmpUrl: string): NapiResult;
  static stopPush(): NapiResult;
  static pushStatus(): NapiResult;
  static videoStop(): NapiResult;
  static videoProbe(): NapiResult;
  static videoTranscodeStatus(): NapiResult;
  static extractMedia(srcPath: string, dstPath: string, type: string): NapiResult;
  static setVolume(volume: number): NapiResult;
  static decoderSetHardware(on: boolean): NapiResult;
  static imageProbe(path: string): NapiResult;
  static probe(path: string): string;
  static readPackets(path: string): string;
  static decodeToWav(path: string, wavPath: string): string;
  static playerOpen(path: string): NapiResult;
  static playerOpenFd(fd: number): NapiResult;
  static playerPlay(): NapiResult;
  static playerPause(): NapiResult;
  static playerStop(): NapiResult;
  static playerStatus(): NapiResult;
  static playerRelease(): NapiResult;
  static transcodeToAac(srcFd: number, dstFd: number): NapiResult;
  static transcodeTo(srcFd: number, dstFd: number, format: string, bitrateKbps?: number): NapiResult;
  static transcodeByPath(srcPath: string, dstPath: string, format: string, bitrateKbps?: number): NapiResult;
  static hardwareProbe(): NapiResult;
  static capabilityReport(): NapiResult;
}
