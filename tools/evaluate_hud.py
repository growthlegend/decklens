"""Benchmark pairs of unseen nicknames and clan titles after H.264 compression."""
from argparse import ArgumentParser
from collections import defaultdict
from io import BytesIO
from pathlib import Path
import shutil
import subprocess as sub
import tempfile

from PIL import Image, ImageDraw, ImageOps

from evaluate_nicks import validate

PROFILES = {"regular": (18, "null"), "reduced": (26, "scale=590:1280,pad=720:1280:(ow-iw)/2:0:black")}
COLORS = ((255, 103, 121), (255, 196, 56), (255, 255, 255))


def pairs(data, split):
    groups = defaultdict(list)
    for prefix in ("", "styles-", "mixed-", "unknown-"):
        part = data / (prefix + split)
        for i, row in enumerate(part.with_suffix(".tsv").read_text(encoding="utf-8").splitlines()):
            group, _, text = row.split("\t")
            if prefix == "unknown-":
                group = "rare-" + group
            groups[group].append((text, part / f"{i}.pgm"))
    if len(groups) != 28:
        raise ValueError("Missing groups in the full dataset")
    # Use different strings for both fields. Select before rendering or decoding.
    for group, samples in groups.items():
        clans = [p for p in samples[10:] if 3 <= len(p[0]) <= 10]
        for i in range(10):
            yield group, i, samples[i], clans[i]


def frame(base, replay, color, name, clan):
    canvas = base.copy()
    draw = ImageDraw.Draw(canvas)
    if replay:
        draw.rectangle((531, 81, 792, 111), fill=(27, 27, 27))
        draw.rectangle((541, 132, 728, 162), fill=(222, 27, 27))
    else:
        draw.rectangle((46, 67, 490, 138), fill=(22, 33, 53))

    def put(path, x, y, height, limit, rgb):
        with Image.open(path) as src:
            glyph = ImageOps.invert(ImageOps.crop(src, 14))
        width = min(limit, round(glyph.width * height / glyph.height))
        if replay:
            x -= width
        mask = glyph.resize((width, height), Image.Resampling.LANCZOS)
        canvas.paste(rgb, (x, y, x + width, y + height), mask)

    if replay:
        put(name, 788, 83, 26, 247, COLORS[2])
        put(clan, 724, 135, 22, 178, COLORS[2])
    else:
        put(name, 55, 73, 26, 386, color)
        put(clan, 55, 107, 22, 245, COLORS[2])
    return canvas.tobytes()


def render(data, split, work):
    live = Image.open("tests/frame.png").convert("RGB")
    replay = Image.open(BytesIO(sub.check_output(["./build/ocr", "--replay-ppm"]))).convert("RGB")
    args = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-s", "800x1732",
            "-pix_fmt", "rgb24", "-framerate", "4", "-i", "pipe:0"]
    for profile, (crf, vf) in PROFILES.items():
        args += ["-vf", vf, "-an", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast",
                 "-threads", "2", "-crf", str(crf), "-g", "4", work / (profile + ".mp4")]
    manifest = work / "labels.tsv"
    with sub.Popen(args, stdin=sub.PIPE) as encoder, manifest.open("w", encoding="utf-8") as labels:
        for group, i, (name, nick), (clan, team) in pairs(data, split):
            for layout, image in (("live", live), ("replay", replay)):
                encoder.stdin.write(frame(image, layout == "replay", COLORS[i % 3], nick, team))
                print(group, layout, name, clan, sep="\t", file=labels)
    if encoder.returncode:
        raise RuntimeError("H.264 encoding failed")
    return manifest


def score(binary, manifest, work, profile, output):
    result = sub.run([binary, work / (profile + ".mp4"), manifest], check=True,
                     stdout=sub.PIPE, encoding="utf-8")
    rows = [s.split("\t") for s in result.stdout.splitlines()]
    if len(rows) != 560:
        raise ValueError("Incomplete HUD results")
    output.write_text(result.stdout, encoding="utf-8")
    for mode in ("live", "replay", "all"):
        data = [r for r in rows if mode == "all" or r[1] == mode]
        nick, clan, both = (sum(int(row[i]) for row in data) for i in (5, 6, 7))
        print(f"{profile:8} {mode:6} n={len(data)} nick={nick} clan={clan} pair={both} "
              f"({both/len(data):.1%})", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser()
    parser.add_argument("--split", choices=("dev", "test"), default="test")
    parser.add_argument("--data", type=Path, default=Path("build/nicks"))
    parser.add_argument("--out", type=Path, default=Path("build/evaluation"))
    parser.add_argument("--weights", type=Path, default=Path("assets"))
    args = parser.parse_args()
    validate(args.data)
    args.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as directory:
        work = Path(directory)
        binary = work / "hud-eval"
        shutil.copy2("build/hud-eval", binary)
        (work / "assets").symlink_to(args.weights.resolve())
        manifest = render(args.data, args.split, work)
        for profile in PROFILES:
            score(binary, manifest, work, profile, args.out / f"hud-{args.split}-{profile}.tsv")
