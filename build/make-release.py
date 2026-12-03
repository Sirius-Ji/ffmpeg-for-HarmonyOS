"""生成 Release 资源包：每个 ABI 一个 zip，内含 include/ + .so + 许可证。

打包完成后会调用 build/check-release.py 自动校验（组件 / 包内容 / README 一致性），
校验失败就删掉本次产物并以非零退出码结束。

用法:
    python build/make-release.py
    RELEASE_VERSION=n9.0-ohos python build/make-release.py

产物:
    dist/release/ffmpeg-<version>-<abi>.zip
    dist/release/BUILD-INFO-<abi>.txt     # 独立附件（同时也在 zip 内）
    dist/release/SHA256SUMS.txt
"""
import hashlib
import os
import re
import subprocess
import sys
import zipfile
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION = os.environ.get("RELEASE_VERSION", "n9.0-ohos")
OUTDIR = os.path.join(ROOT, "dist", "release")
CHECKER = os.path.join(ROOT, "build", "check-release.py")
ABIS = ("arm64-v8a", "x86_64")

# v0.1.1：libavfilter 不随包发布；libmp3lame 是 MP3 编码的运行时依赖，必须一起发
LIB_NAMES = ["avcodec", "avformat", "avutil", "swresample", "avfilter", "swscale", "mp3lame", "ffz"]
LIB_RE = re.compile(r"^lib(%s)\.so\.(\d+)$" % "|".join(LIB_NAMES))

COMPONENTS = {
    "protocols": "file,tcp,udp,http,rtmp",
    "network": "1",
    "tls": "0",
    "decoders": "aac ac3 eac3 alac ape dca flac mp3 mp3float opus pcm_s16le pcm_s24le pcm_s32le wmav2 h264_oh hevc_oh h264 hevc png mjpeg srt subrip ass webvtt prores dnxhd qtrle movtext",
    "encoders": "aac alac flac libmp3lame opus pcm_s16le pcm_s24le h264_oh hevc_oh srt ass webvtt gif",
    "muxers": "mp4 mov ipod mp3 flac wav matroska adts ogg opus mpegts flv srt ass webvtt gif avi",
    "demuxers": "mov matroska ogg flac ape dsf wav mp3 aac tta wv caf asf mpegts flv image2 srt ass webvtt mxf avi",
    "bsf": "aac_adtstoasc extract_extradata h264_mp4toannexb",
    "parsers": "aac ac3 dca flac h264 hevc mpegaudio opus srt ass webvtt",
    "notes": "MP3 编码走 libmp3lame（LGPL-2.1）；Opus 编码为 FFmpeg 原生实验性实现，需 strict_std_compliance=EXPERIMENTAL",
}


def release_tag():
    env = os.environ.get("RELEASE_TAG")
    if env:
        return env.strip()
    # 只认严格 vX.Y.Z 发布标签；忽略 v0.1.5-fix 这类本地后缀标签
    try:
        out = subprocess.check_output(["git", "tag", "--list", "v*"],
                                      cwd=ROOT, text=True, stderr=subprocess.DEVNULL)
    except Exception:  # noqa: BLE001
        return "dev"
    tags = [t.strip() for t in out.splitlines() if re.fullmatch(r"v\d+\.\d+\.\d+", t.strip())]
    if not tags:
        return "dev"
    return max(tags, key=lambda t: tuple(int(x) for x in t[1:].split(".")))


TAG = release_tag()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sha256_bytes(data):
    h = hashlib.sha256()
    h.update(data)
    return h.hexdigest()


def build_info(abi, files):
    lines = [
        f"ffmpeg-{VERSION}-{abi} 1.0.0",
        "release_notes: v1.0.0 · input policy + push lifecycle + subtitle options + x86 static-only",
        "",
        "components:",
        f"protocols: {COMPONENTS['protocols']}",
    ]
    for kind in ("network", "tls", "decoders", "encoders", "muxers", "demuxers", "bsf", "parsers"):
        if kind in ("network", "tls"):
            lines.append(f"CONFIG_{kind.upper()}={COMPONENTS[kind]}")
        else:
            lines.append(f"{kind}: {COMPONENTS[kind]}")
    lines.append(f"notes: {COMPONENTS['notes']}")
    lines.append("")
    for name, data in sorted(files):
        lines.append(f"{name} {len(data)} {sha256_bytes(data)}")
    return "\n".join(lines) + "\n"


def main():
    shutil.rmtree(OUTDIR, ignore_errors=True)
    os.makedirs(OUTDIR, exist_ok=True)
    os.makedirs(OUTDIR, exist_ok=True)

    # 清掉旧产物，避免校验时把上一版当成这一版
    for fn in os.listdir(OUTDIR):
        if fn.endswith(".zip") or fn == "SHA256SUMS.txt" or fn.startswith("BUILD-INFO"):
            os.remove(os.path.join(OUTDIR, fn))

    made = []
    infos = {}
    for abi in ABIS:
        src = os.path.join(ROOT, "prebuilt", abi)
        if not os.path.isdir(src):
            print(f"skip {abi}: 没有 {src}")
            continue

        libdir = os.path.join(src, "lib")
        lib_files = {}
        for fn in sorted(os.listdir(libdir)):
            if LIB_RE.match(fn) and os.path.isfile(os.path.join(libdir, fn)):
                lib_files[fn] = os.path.join(libdir, fn)
        if not lib_files:
            print(f"skip {abi}: lib 目录里没匹配到 .so")
            continue

        name = f"ffmpeg-{VERSION}-{abi}.zip"
        out = os.path.join(OUTDIR, name)
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for dirpath, _dirs, files in os.walk(os.path.join(src, "include")):
                for fn in files:
                    p = os.path.join(dirpath, fn)
                    z.write(p, os.path.relpath(p, src).replace(os.sep, "/"))
            for fn, p in lib_files.items():
                z.write(p, "lib/" + fn)
            z.write(os.path.join(ROOT, "NOTICE.md"), "NOTICE.md")
            for lp in sorted(os.listdir(os.path.join(ROOT, "LICENSES"))):
                srcp = os.path.join(ROOT, "LICENSES", lp)
                if os.path.isfile(srcp):
                    z.write(srcp, "LICENSES/" + lp)
            for dirpath, _dirs, files in os.walk(os.path.join(ROOT, "RELINK")):
                for fn in files:
                    srcp = os.path.join(dirpath, fn)
                    z.write(srcp, os.path.relpath(srcp, ROOT).replace(os.sep, "/"))
            z.write(os.path.join(ROOT, "build", "ffmpeg-ohos-config.cmake"),
                    "lib/cmake/ffmpeg_ohos/ffmpeg-ohos-config.cmake")
            z.write(os.path.join(ROOT, "build", "ffmpeg_ohos-config.cmake"),
                    "lib/cmake/ffmpeg_ohos/ffmpeg_ohos-config.cmake")
        with zipfile.ZipFile(out, "r") as zr:
            entries = [(n, zr.read(n)) for n in zr.namelist()
                       if n != "BUILD-INFO.txt" and not n.endswith("/")]
        info = build_info(abi, entries)
        with zipfile.ZipFile(out, "a", zipfile.ZIP_DEFLATED, compresslevel=9) as za:
            za.writestr("BUILD-INFO.txt", info)

        made.append((out, os.path.getsize(out)))
        infos[abi] = (lib_files, info)
        print(f"{name}: {os.path.getsize(out)/1048576:.2f} MB, {len(lib_files)} libs")

    if not made:
        print("没有生成任何包")
        return 1

    # BUILD-INFO 单独抽出来当 Release 独立附件
    for abi, (_lib_files, info) in infos.items():
        p = os.path.join(OUTDIR, f"BUILD-INFO-{abi}.txt")
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(info)
        made.append((p, os.path.getsize(p)))
        print(f"BUILD-INFO-{abi}.txt: {os.path.getsize(p)} B")

    # 打包后自动校验；失败就删产物、非零退出
    print("\n== 运行 check-release.py ==")
    rc = subprocess.call([sys.executable, CHECKER, "--source-only"])
    if rc != 0:
        print("\n!! 校验失败，删除本次生成的产物")
        for path, _size in made:
            if os.path.exists(path):
                os.remove(path)
        return 1

    sums = os.path.join(OUTDIR, "SHA256SUMS.txt")
    with open(sums, "w", encoding="utf-8", newline="\n") as f:
        for path, _size in made:
            f.write(f"{sha256(path)}  {os.path.basename(path)}\n")
    print("\nSHA256SUMS:", sums)
    print("done.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
