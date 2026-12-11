#!/usr/bin/env python3
"""Mux the narration tracks onto the real screen recording.

`scripts/demo-video.sh` writes `evidence/demo-marks.txt` with one
`<epoch> <section>` line per section.  This tool uses those marks to place the
AIFF narration tracks at the matching video times, trims the pre-roll, and adds
a small research-prototype footer.

    python3 tools/mux_demo_video.py \
        --video ~/qnx/echodock-vm/video/demo-raw.mp4 \
        --marks evidence/demo-marks.txt \
        --vo-dir ~/qnx/echodock-vm/video/vo2 \
        --out ~/qnx/echodock-vm/video/demo-final.mp4

Requires Pillow and ffmpeg on PATH.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H = 1280, 720
FOOTER_H = 24
FONT = "/System/Library/Fonts/Menlo.ttc"

# section mark -> narration file
TRACKS = {
    "boot": "00-intro",
    "identity": "01-identity",
    "normal": "02-normal",
    "ctrl": "03-ctrl",
    "safety": "04-safety",
    "stale": "05a-stale",
    "overforce": "05b-overforce",
    "recovery": "06-host",
    "outro": "07-outro",
}


def read_marks(path: Path) -> dict[str, float]:
    marks: dict[str, float] = {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if not line:
            continue
        ts, name = line.split(None, 1)
        marks[name] = float(ts)
    return marks


def footer(path: Path) -> None:
    img = Image.new("RGB", (W, FOOTER_H), (22, 27, 34))
    d = ImageDraw.Draw(img)
    small = ImageFont.truetype(FONT, 13)
    d.text((20, 5), "EchoDock  ·  QNX 8.0  ·  aarch64le  ·  QEMU", font=small, fill=(201, 209, 217))
    right = "Research prototype - not a medical device"
    d.text((W - 20 - small.getlength(right), 5), right, font=small, fill=(139, 148, 158))
    img.save(path)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--video", required=True, type=Path)
    ap.add_argument("--marks", required=True, type=Path)
    ap.add_argument("--vo-dir", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--trim", type=float, default=2.0,
                    help="seconds of pre-roll to remove (default 2.0)")
    ap.add_argument("--boot-at", type=float, default=2.05,
                    help="video time of the first mark before trimming")
    ap.add_argument("--lead", type=float, default=0.3,
                    help="narration start after each section mark")
    ap.add_argument("--end-hold", type=float, default=0.8,
                    help="keep this much video after the final mark")
    args = ap.parse_args()

    marks = read_marks(args.marks)
    if "boot" not in marks:
        raise SystemExit("marks file has no boot mark")
    boot = marks["boot"]

    # The recording starts a little before the banner; --trim cuts that.
    base = args.boot_at - args.trim

    inputs = ["-i", str(args.video)]
    filters: list[str] = []
    labels: list[str] = []
    n = 1
    end = 0.0
    for section, track in TRACKS.items():
        if section not in marks:
            print(f"warning: no {section} mark", file=sys.stderr)
            continue
        audio = args.vo_dir / f"{track}.aiff"
        if not audio.exists():
            print(f"warning: missing {audio}", file=sys.stderr)
            continue
        delay = max(0.0, base + marks[section] - boot + args.lead)
        inputs += ["-i", str(audio)]
        filters.append(f"[{n}:a]aresample=48000,adelay={int(delay * 1000)}:all=1[a{n}]")
        labels.append(f"[a{n}]")
        dur = float(subprocess.check_output(
            ["ffprobe", "-v", "error", "-show_entries", "format=duration",
             "-of", "default=nw=1:nk=1", str(audio)], text=True).strip())
        end = max(end, delay + dur)
        print(f"{section:10s} {delay:6.2f}s  {track}")
        n += 1

    if not labels:
        raise SystemExit("no narration tracks found")

    filters.append(
        "".join(labels)
        + f"amix=inputs={len(labels)}:normalize=0:duration=longest,"
        + "alimiter=limit=0.95,apad=pad_dur=1[aout]"
    )

    footer_png = args.out.with_suffix(".footer.png")
    footer(footer_png)

    # Keep the last frame alive if the narration outlasts the capture, but
    # trim the idle prompt after the final mark.
    raw_end = float(subprocess.check_output(
        ["ffprobe", "-v", "error", "-show_entries", "format=duration",
         "-of", "default=nw=1:nk=1", str(args.video)], text=True).strip())
    video_end = raw_end - args.trim
    if "end" in marks:
        marked_end = base + marks["end"] - boot + args.end_hold
        video_end = min(video_end, marked_end)
    total = max(video_end, end) + 0.5

    # The footer is the last input; its index is n.
    inputs += ["-i", str(footer_png)]
    footer_idx = n
    vf = (
        f"trim=start={args.trim},setpts=PTS-STARTPTS,"
        f"fade=t=in:st=0:d=0.35,"
        f"tpad=stop_mode=clone:stop_duration={max(0.0, total - video_end):.2f}"
    ) + f"[v0];[v0][{footer_idx}:v]overlay=0:{H - FOOTER_H}[vout]"

    cmd = [
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
        *inputs,
        "-filter_complex", ";".join(filters + [vf]),
        "-map", "[vout]", "-map", "[aout]",
        "-t", f"{total:.2f}",
        "-c:v", "libx264", "-preset", "medium", "-crf", "19",
        "-pix_fmt", "yuv420p", "-r", "30",
        "-c:a", "aac", "-b:a", "160k",
        "-movflags", "+faststart",
        str(args.out),
    ]
    print("running ffmpeg")
    subprocess.run(cmd, check=True)
    print(f"wrote {args.out} ({total:.1f}s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
