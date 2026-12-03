#!/usr/bin/env python3
"""Verify that the NAPI descriptor surface is mirrored in every public declaration."""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAPI = os.path.join(ROOT, "harmony/ffmpeg_ohos/src/main/cpp/napi_init.cpp")
DTS = [
    os.path.join(ROOT, "harmony/ffmpeg_ohos/Index.d.ts"),
    os.path.join(ROOT, "harmony/ffmpeg_ohos/src/main/cpp/types/libentry/index.d.ts"),
]
ETS = os.path.join(ROOT, "harmony/ffmpeg_ohos/src/main/ets/FFmpegOhos.ets")

required = [
    "videoPlay", "videoTranscode", "videoTranscodeStatus",
    "extractSubtitle", "openUrlWithCustomIo", "feedNetworkData",
    "stopNetworkStream", "networkStreamStatus", "pushStream",
    "stopPush", "pushStatus", "capabilityReport",
]

def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()

napi = read(NAPI)
texts = [read(p) for p in DTS] + [read(ETS)]
missing = []
for name in required:
    if f'"{name}"' not in napi:
        missing.append(f"NAPI missing {name}")
    for path, text in zip(DTS + [ETS], texts):
        if name not in text:
            missing.append(f"{os.path.relpath(path, ROOT)} missing {name}")

for path in DTS:
    text = read(path)
    if "warnings?: string[]" not in text:
        missing.append(f"{os.path.relpath(path, ROOT)} missing NapiResult.warnings?: string[]")
    if "interface ExtractSubtitleOptions" not in text:
        missing.append(f"{os.path.relpath(path, ROOT)} missing ExtractSubtitleOptions")
    if "interface FeedResult" not in text:
        missing.append(f"{os.path.relpath(path, ROOT)} missing FeedResult")

ets = read(ETS)
for symbol in ("ExtractSubtitleOptions", "FeedResult", "capabilityReport"):
    if symbol not in ets:
        missing.append(f"FFmpegOhos.ets missing {symbol}")

if missing:
    print("API surface check FAILED:")
    for item in missing:
        print(" -", item)
    sys.exit(1)
print("OK: NAPI/Index.d.ts/FFmpegOhos.ets API surface synchronized")
