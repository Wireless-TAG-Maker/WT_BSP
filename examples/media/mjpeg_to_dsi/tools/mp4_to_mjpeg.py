#!/usr/bin/env python3
"""将 MP4 转成 ST7102 竖屏使用的基线 JPEG 帧流，并生成固件使用的偏移表。"""

import argparse
from fractions import Fraction
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

WIDTH, HEIGHT = 480, 640
MAX_FPS = 60


def convert(source: Path, output_dir: Path) -> None:
    ffmpeg = shutil.which("ffmpeg")
    ffprobe = shutil.which("ffprobe")
    if ffmpeg is None or ffprobe is None:
        raise SystemExit("Install FFmpeg and add both ffmpeg and ffprobe to PATH.")

    # V:0 与下面转码的流一致，会跳过封面。变帧率视频按平均帧率转换成固定间隔。
    probe = subprocess.run([
        ffprobe, "-v", "error", "-select_streams", "V:0", "-show_entries", "stream=avg_frame_rate",
        "-of", "default=noprint_wrappers=1:nokey=1", str(source),
    ], check=True, capture_output=True, text=True)
    try:
        fps = Fraction(probe.stdout.strip())
    except (ValueError, ZeroDivisionError):
        raise SystemExit("The first video stream has no usable average frame rate.") from None
    if fps <= 0:
        raise SystemExit("The first video stream must have a positive average frame rate.")
    fps = min(fps, Fraction(MAX_FPS))

    output_dir.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output_dir) as temporary_dir:
        work = Path(temporary_dir)
        # dar 包含素材的像素宽高比。YUV420 要求偶数边长，余下区域居中补白。
        filters = (
            f"fps={fps},"
            f"scale=w='max(2,trunc(min({WIDTH},{HEIGHT}*dar)/2)*2)':"
            f"h='max(2,trunc(min({HEIGHT},{WIDTH}/dar)/2)*2)',"
            f"setsar=1,pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:white"
        )
        subprocess.run([
            ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-i", str(source),
            "-map", "0:V:0", "-an", "-vf", filters, "-c:v", "mjpeg",
            "-pix_fmt", "yuvj420p", "-q:v", "7", str(work / "frame-%08d.jpg"),
        ], check=True)

        # 每个独立文件恰好是一帧，记录写入位置即可给固件提供完整 JPEG 的边界。
        stream = work / "animation.mjpeg"
        offsets = [0]
        with stream.open("wb") as target:
            for frame in sorted(work.glob("frame-*.jpg")):
                target.write(frame.read_bytes())
                offsets.append(target.tell())
        if len(offsets) == 1:
            raise SystemExit("The input video produced no frames.")
        if offsets[-1] > 0xFFFFFFFF:
            raise SystemExit("The MJPEG stream exceeds the 32-bit frame offset range.")

        rows = [", ".join(map(str, offsets[i:i + 8])) for i in range(0, len(offsets), 8)]
        header = work / "animation_frames.h"
        header.write_text(
            "/**\n * @file animation_frames.h\n"
            " * @brief 内嵌 MJPEG 的播放参数与帧偏移，由 mp4_to_mjpeg.py 生成。\n */\n"
            "#ifndef MJPEG_TO_DSI_ANIMATION_FRAMES_H\n#define MJPEG_TO_DSI_ANIMATION_FRAMES_H\n\n"
            "#include <stdint.h>\n\n"
            f"#define ANIMATION_WIDTH {WIDTH}U\n#define ANIMATION_HEIGHT {HEIGHT}U\n"
            f"#define ANIMATION_FPS_NUM {fps.numerator}U\n#define ANIMATION_FPS_DEN {fps.denominator}U\n"
            f'#define ANIMATION_FPS_TEXT "{fps}"\n#define ANIMATION_FRAME_COUNT {len(offsets) - 1}U\n\n'
            "/** 每帧在裸 JPEG 流中的起始字节，最后一项为流总长度。 */\n"
            "static const uint32_t animation_frame_offsets[ANIMATION_FRAME_COUNT + 1U] = {\n    "
            + ",\n    ".join(rows) + ",\n};\n\n#endif\n",
            encoding="utf-8",
        )
        # 帧流和偏移表配套发布。两次替换之间若中断，缺失的表会让下次构建重新生成。
        final_header = output_dir / header.name
        final_header.unlink(missing_ok=True)
        stream.replace(output_dir / stream.name)
        header.replace(final_header)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="input MP4 video")
    parser.add_argument("output_dir", type=Path, help="directory for animation.mjpeg and animation_frames.h")
    args = parser.parse_args()
    convert(args.input, args.output_dir)
