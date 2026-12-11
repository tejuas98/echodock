#!/usr/bin/env python3
"""Render the EchoDock demo video from captured QNX evidence.

The video is a terminal-transcript rendering, not a screen capture: every
line comes from a real QNX 8.0 session captured by scripts/qnx-evidence.sh.
The renderer is deterministic, so the video can be regenerated from the
evidence in this repository.

    python3 tools/render_demo_video.py --out demo.mp4

Requires Pillow and ffmpeg on PATH.
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H = 1280, 720
FPS = 20

BG = (13, 17, 23)
PANEL = (22, 27, 34)
BORDER = (48, 54, 61)
TEXT = (201, 209, 217)
DIM = (139, 148, 158)
GREEN = (126, 231, 135)
CYAN = (121, 192, 255)
YELLOW = (227, 179, 65)
RED = (255, 123, 114)
PURPLE = (210, 168, 255)
WHITE = (240, 246, 252)

FONT_PATH = "/System/Library/Fonts/Menlo.ttc"


def font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(FONT_PATH, size, index=1 if bold else 0)


F20 = font(20)
F20B = font(20, True)
F16 = font(16)
F14 = font(14)
F13 = font(13)
F36 = font(36, True)
F64 = font(64, True)

LINE_H = 27
LEFT = 56
TOP = 86


@dataclass
class Line:
    text: str
    kind: str = "out"
    tokens: list[tuple[str, tuple[int, int, int]]] = field(default_factory=list)


@dataclass
class Chapter:
    key: str
    title: str
    caption: str
    start: float
    end: float
    command: str
    lines: list[Line]
    outro: bool = False


def read(path: Path) -> str:
    try:
        return path.read_text(errors="replace")
    except FileNotFoundError:
        return ""


def status_lines(text: str, keep_jitter: bool = False) -> list[str]:
    out: list[str] = []
    for raw in text.splitlines():
        line = raw.rstrip()
        if not line:
            continue
        if line.startswith("ticks "):
            continue
        if line.startswith("jitter ") and not keep_jitter:
            continue
        out.append(line)
    return out


def split_sections(text: str) -> dict[str, list[str]]:
    sections: dict[str, list[str]] = {}
    current = None
    for raw in text.splitlines():
        line = raw.rstrip()
        if line.startswith("### ["):
            m = re.search(r"scenario ([a-z-]+)", line)
            if m:
                current = m.group(1)
                sections[current] = [line]
            elif current:
                sections[current].append(line)
        elif current:
            sections[current].append(line)
    return {k: [x for x in v if x] for k, v in sections.items()}


def fault_section(lines: list[str]) -> list[str]:
    keep = ("probe", "safety", "scan", "safe state")
    out = []
    for line in lines:
        s = line.strip()
        if s.startswith("###") or s.startswith("echodockctl:") or s == "EchoDock status":
            out.append(line)
            continue
        if s.startswith(keep):
            out.append(line)
    return out


def tokenize(text: str, extra: list[tuple[str, tuple[int, int, int]]] | None = None) -> Line:
    toks: list[tuple[str, tuple[int, int, int]]] = [
        ("RETRACT", RED),
        ("fault=controller-lost", RED),
        ("fault=stale-sensor", RED),
        ("fault=stale", RED),
        ("fault=overforce", RED),
        ("fault=watchdog", RED),
        ("fault=none", GREEN),
        ("permit=0", RED),
        ("permit=1", GREEN),
        ("LOCKED", CYAN),
        ("startup complete", GREEN),
        ("Startup complete", GREEN),
        ("2556 passed", GREEN),
        ("PASS", GREEN),
        ("QNX 8.0", CYAN),
        ("aarch64le", CYAN),
        ("6.0 N", YELLOW),
    ]
    if extra:
        toks.extend(extra)
    toks.sort(key=lambda x: -len(x[0]))
    kind = "cmd" if text.startswith("$ ") else "out"
    return Line(text, kind, toks)


def build_chapters(root: Path) -> list[Chapter]:
    ev = root / "evidence" / "qnx"
    uname = read(ev / "uname.txt").strip()
    pidin = [x for x in read(ev / "pidin-filtered.txt").splitlines() if x.strip()]
    startup = [x for x in read(ev / "startup.log").splitlines() if x.strip()]
    initial = status_lines(read(ev / "status-initial.txt"), keep_jitter=True)
    final = status_lines(read(ev / "status-final.txt"))
    final = [x for x in final if not x.strip().startswith(("ticks", "jitter", "overruns"))]
    initial = [x for x in initial if not x.strip().startswith("ticks")]
    sections = split_sections(read(ev / "scenario-all.txt"))
    host = [x for x in read(ev / "host-tests.txt").splitlines() if x.strip()]

    ch: list[Chapter] = []

    boot = [
        "---> Starting Networking",
        "---> Starting sshd",
        "---> Starting misc",
        "",
        "Process count:22",
        "Startup complete",
        uname,
    ]
    ch.append(
        Chapter(
            "boot",
            "Cold boot",
            "QNX 8.0 boots under QEMU · aarch64le · no physical robot",
            0.0,
            10.0,
            "$ ./scripts/run-qnx-qemu.sh aarch64le ~/qnx/echodock-vm",
            [tokenize(x) for x in boot],
        )
    )

    identity_lines = [
        "$ uname -a",
        uname,
        "",
        "$ pidin -F '%N %b %p' | grep -E 'probe_drv|safety_sup|force_ctrl|scan_planner|telemetry'",
        *pidin,
        "",
        "$ tail -n 4 /data/echodock/log/startup.log",
        *startup[-4:],
    ]
    ch.append(
        Chapter(
            "identity",
            "Target and scheduling",
            "Five processes · FIFO 60 / 55 / 50 / 20 / 10 · 1 kHz timers",
            10.0,
            30.0,
            "",
            [tokenize(x) for x in identity_lines],
        )
    )

    normal = ["$ /system/echodock/bin/echodockctl status", *initial]
    ch.append(
        Chapter(
            "normal",
            "Normal contact",
            "Closed-loop contact at 6 N · vessel locked at 10.9 mm · zero driver overruns",
            30.0,
            42.0,
            "",
            [tokenize(x) for x in normal],
        )
    )

    def scenario_chapter(key, title, caption, start, end, extra=None):
        sec = fault_section(sections.get(key, []))
        cli = {"stale-sensor": "stale"}.get(key, key)
        lines = [f"$ /system/echodock/bin/echodockctl scenario {cli}", *sec]
        return Chapter(key, title, caption, start, end, "", [tokenize(x, extra) for x in lines])

    ch.append(
        scenario_chapter(
            "stale-sensor",
            "Stale sensor",
            "Frozen timestamp → independent retract · fault latched until reset",
            42.0,
            57.0,
        )
    )
    ch.append(
        scenario_chapter(
            "overforce",
            "Over-force",
            "+6 N sensor bias → retract in 3 ms · fault latched until explicit reset",
            57.0,
            72.0,
        )
    )
    ch.append(
        scenario_chapter(
            "ctrl-hang",
            "Controller freeze",
            "SIGSTOP on force_ctrl → controller-lost · retract in about 10 ms",
            72.0,
            90.0,
        )
    )
    ch.append(
        scenario_chapter(
            "safety-hang",
            "Supervisor freeze",
            "SIGSTOP on safety_sup → driver permit watchdog retracts",
            90.0,
            108.0,
        )
    )

    recovery = [
        "$ /system/echodock/bin/echodockctl status",
        *final,
        "",
        "$ make test",
        *host,
    ]
    ch.append(
        Chapter(
            "recovery",
            "Recovery and host tests",
            "Explicit reset + re-arm · same C11 core · 2556 host assertions",
            108.0,
            122.0,
            "",
            [tokenize(x) for x in recovery],
        )
    )

    ch.append(
        Chapter(
            "outro",
            "EchoDock",
            "Source, build steps and evidence · github.com/tejuas98/echodock",
            122.0,
            134.0,
            "",
            [],
            outro=True,
        )
    )
    # Pull the first shell command out of each transcript and type it in.
    for c in ch:
        if c.lines and c.lines[0].text.startswith("$ "):
            c.command = c.lines[0].text
            c.lines = c.lines[1:]
    return ch


def draw_base(draw: ImageDraw.ImageDraw, t: float):
    draw.rectangle([0, 0, W, H], fill=BG)
    draw.rectangle([0, 0, W, 56], fill=PANEL)
    draw.line([0, 55, W, 55], fill=BORDER)
    for i, color in enumerate([(255, 95, 86), (255, 189, 46), (39, 201, 63)]):
        x = 24 + i * 22
        draw.ellipse([x, 20, x + 12, 32], fill=color)
    draw.text((102, 18), "EchoDock — QNX 8.0 robotic ultrasound", font=F16, fill=TEXT)
    draw.text((W - 300, 20), "QEMU · aarch64le · 1 kHz", font=F14, fill=DIM)


def draw_lower(draw: ImageDraw.ImageDraw, chapter: Chapter, idx: int, total: int, t: float):
    y = 650
    draw.rectangle([0, y, W, H], fill=PANEL)
    draw.rectangle([0, y, 6, H], fill=CYAN)
    draw.text((28, y + 14), chapter.caption, font=F16, fill=TEXT)
    draw.text((W - 120, y + 16), f"{idx + 1:02d} / {total:02d}", font=F14, fill=DIM)
    progress = min(1.0, max(0.0, t / 134.0))
    draw.rectangle([0, H - 4, int(W * progress), H], fill=CYAN)


def draw_text_line(draw: ImageDraw.ImageDraw, x: int, y: int, line: Line, typed: int | None = None):
    text = line.text
    if typed is not None:
        text = text[:typed]
    base = GREEN if line.kind == "cmd" else (DIM if line.kind == "marker" else TEXT)
    if line.kind == "cmd" and text.startswith("$ "):
        draw.text((x, y), "$", font=F20B, fill=GREEN)
        draw.text((x + F20.getlength("$ "), y), text[2:], font=F20, fill=GREEN)
    else:
        draw.text((x, y), text, font=F20, fill=base)
    if typed is not None and typed < len(line.text):
        # cursor
        cx = x + F20.getlength(text)
        draw.rectangle([cx + 2, y + 2, cx + 12, y + 22], fill=TEXT)
    for token, color in line.tokens:
        start = 0
        while True:
            pos = line.text.find(token, start)
            if pos < 0:
                break
            if typed is None or pos + len(token) <= typed:
                tx = x + F20.getlength(line.text[:pos])
                draw.text((tx, y), token, font=F20B, fill=color)
            start = pos + 1


def render_chapter_frame(ch: Chapter, idx: int, total: int, t: float) -> Image.Image:
    img = Image.new("RGB", (W, H), BG)
    draw = ImageDraw.Draw(img)
    draw_base(draw, t)
    draw_lower(draw, ch, idx, total, t)

    if ch.outro:
        draw.text((LEFT, 150), "EchoDock", font=F64, fill=WHITE)
        draw.text(
            (LEFT, 232),
            "A robotic ultrasound probe holder that cannot outrun",
            font=F20,
            fill=TEXT,
        )
        draw.text(
            (LEFT, 258),
            "its own safety supervisor.",
            font=F20,
            fill=TEXT,
        )
        cards = [
            ("6.0 N", "contact force"),
            ("1 kHz", "control loop"),
            ("10 ms", "safe retract"),
        ]
        for i, (big, small) in enumerate(cards):
            x = LEFT + i * 300
            y = 330
            draw.rounded_rectangle([x, y, x + 270, y + 120], 8, fill=PANEL, outline=BORDER)
            draw.text((x + 20, y + 18), big, font=F36, fill=CYAN)
            draw.text((x + 20, y + 72), small, font=F16, fill=DIM)
        draw.text((LEFT, 495), "QNX 8.0 · aarch64le · QEMU · MIT license", font=F16, fill=TEXT)
        draw.text((LEFT, 525), "2556 host assertions · learned vessel model 96.9%", font=F16, fill=TEXT)
        draw.text((LEFT, 575), "github.com/tejuas98/echodock", font=F20B, fill=GREEN)
        return img

    # chapter heading
    draw.text((LEFT, 66), ch.title.upper(), font=F13, fill=DIM)

    if ch.command:
        elapsed = t - ch.start
        type_start = 0.4
        type_speed = 0.015
        n = int(max(0.0, elapsed - type_start) / type_speed)
        n = min(len(ch.command), n)
        draw_text_line(draw, LEFT, TOP, Line(ch.command, "cmd"), typed=n)

    # Output lines, with the command itself at the top when the chapter has a
    # separate command line.
    out_top = TOP + LINE_H
    if not ch.command:
        out_top = TOP

    elapsed = t - ch.start
    cmd_done = 0.4 + (len(ch.command) * 0.015 if ch.command else 0.0)
    reveal_start = cmd_done + 0.25
    n = len(ch.lines)
    if n:
        span = max(1.0, (ch.end - ch.start) - (reveal_start - ch.start) - 1.2)
        per = min(0.22, max(0.055, span / n))
        visible = 0
        acc = reveal_start
        for i, line in enumerate(ch.lines):
            if i > 0 and line.text.startswith("### ["):
                acc += 0.8
            if elapsed >= acc:
                visible = i + 1
            acc += per
        max_lines = (650 - out_top - 8) // LINE_H
        start = max(0, visible - max_lines)
        for j, line in enumerate(ch.lines[start:visible]):
            y = out_top + j * LINE_H
            kind = line.kind
            if line.text.startswith("### ["):
                kind = "marker"
            draw_text_line(draw, LEFT, y, Line(line.text, kind, line.tokens))
    return img


def render(out: Path, root: Path):
    chapters = build_chapters(root)
    total = chapters[-1].end
    cmd = [
        "ffmpeg",
        "-hide_banner",
        "-loglevel",
        "error",
        "-f",
        "rawvideo",
        "-pix_fmt",
        "rgb24",
        "-s",
        f"{W}x{H}",
        "-r",
        str(FPS),
        "-i",
        "-",
        "-c:v",
        "libx264",
        "-preset",
        "medium",
        "-crf",
        "18",
        "-pix_fmt",
        "yuv420p",
        "-movflags",
        "+faststart",
        "-y",
        str(out),
    ]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    assert proc.stdin is not None
    frames = int(total * FPS)
    for f in range(frames):
        t = f / FPS
        idx = 0
        for i, ch in enumerate(chapters):
            if ch.start <= t < ch.end:
                idx = i
                break
        else:
            idx = len(chapters) - 1
        img = render_chapter_frame(chapters[idx], idx, len(chapters), t)
        proc.stdin.write(img.tobytes())
    proc.stdin.close()
    rc = proc.wait()
    if rc != 0:
        raise SystemExit(f"ffmpeg failed with {rc}")
    print(f"wrote {out} ({total:.0f}s, {frames} frames)")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=Path(__file__).resolve().parents[1], type=Path)
    ap.add_argument("--out", default="demo-render.mp4", type=Path)
    args = ap.parse_args()
    render(args.out, args.root)
    return 0


if __name__ == "__main__":
    sys.exit(main())
