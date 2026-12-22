"""Render disjoint OCR samples at phone resolution, then normalize like Vision."""
import argparse
from functools import lru_cache
from pathlib import Path
import random

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageOps

from nicknames import EAST, key, make_labels, unknown_rows, UNKNOWN_HAN, UNKNOWN_HANGUL

FONTS = Path("build/ocr-fonts")
HEIGHT, WIDTH, MARGIN = 24, 384, 8


@lru_cache(maxsize=32)
def face(name, index=0, weight=0):
    font = ImageFont.truetype(FONTS / name, 56, index=index,
                              layout_engine=ImageFont.Layout.BASIC)
    if weight:
        axes = font.get_variation_axes()
        font.set_variation_by_axes([weight if a["name"] == b"Weight" else a["default"]
                                    for a in axes])
    return font


@lru_cache(maxsize=None)
def supported(font, char):
    # Refuse the missing-glyph box even when FreeType reports a nonzero advance.
    if char == " ":
        return True
    mask = font.getmask(char)
    missing = font.getmask(chr(0x10ffff))
    return bool(mask.getbbox()) and (mask.size != missing.size or bytes(mask) != bytes(missing))


def choose_font(rng, text, group, split):
    index = {"japanese": 0, "korean": 1, "hans": 2, "hant": 3}.get(group, rng.randrange(4))
    bold = face("NotoSansCJK-Bold.ttc", index)
    regular = face("NotoSansCJK-Regular.ttc", index)
    if group in EAST:
        options = [bold, bold, bold, regular]
    else:
        options = [face("RussoOne-Regular.ttf"), face("LilitaOne-Regular.ttf"),
                   face("Rubik[wght].ttf", 0, 800), face("Rubik[wght].ttf", 0, 600),
                   face("NotoSans[wdth,wght].ttf", 0, 800),
                   face("NotoSans[wdth,wght].ttf", 0, 600), bold, regular]
    rng.shuffle(options)
    if split == "test" and group not in EAST and rng.random() < .28:
        options.insert(0, face("Exo2[wght].ttf", 0, 800))  # never used in training
    for font in options:
        if all(supported(font, ch) for ch in text):
            return font
    raise ValueError(f"No font covers {text!r}")


def render(rng, split, group, text):
    font = choose_font(rng, text, group, split)
    stroke = rng.choice((0, 0, 0, 1))
    left, top, right, bottom = font.getbbox(text, stroke_width=stroke)
    image = Image.new("L", (right - left + 6, bottom - top + 6))
    ImageDraw.Draw(image).text((3-left, 3-top), text, font=font, fill=255, stroke_width=stroke)
    image = image.crop(image.getbbox())
    h = rng.randint(18 if group in EAST else 14, 33)
    w = max(1, round(h * image.width / image.height * rng.uniform(.86, 1.12)))
    image = image.resize((w, h), Image.Resampling.LANCZOS)
    if rng.random() < .4:
        image = image.filter(ImageFilter.GaussianBlur(rng.uniform(.15, .55)))
    threshold, gain = rng.randint(90, 158), rng.choice((3, 5, 10, 255))
    image = image.point(lambda x: (x - threshold) * gain + 128)
    image = image.crop(image.point(lambda x: 255 if x >= 128 else 0).getbbox())
    # Match the 56-pixel text body and 14-pixel margins of vision.cpp.
    body = image.resize((max(1, round(56 * image.width / image.height)), 56), Image.Resampling.BICUBIC)
    width = max(1, round(HEIGHT * body.width / body.height))
    if width + 2*MARGIN > WIDTH:
        raise ValueError(f"Oversize sample {text!r}")
    tensor = body.resize((width, HEIGHT), Image.Resampling.BILINEAR)
    return body, np.asarray(tensor), font.getname()[0]


def save_samples(dest, split, rows, table, rng):
    n = len(rows)
    training = split in ("train", "extra")
    if not training:
        (dest/split).mkdir(exist_ok=True)
    x = np.zeros((n, HEIGHT, WIDTH), dtype=np.uint8)
    y = np.zeros((n, 16), dtype=np.int32)
    widths = np.zeros(n, dtype=np.int32)
    with (dest/f"{split}.tsv").open("w", encoding="utf-8") as labels:
        for i, (group, s, encoded) in enumerate(rows):
            body, pixels, font = render(rng, split, group, s)
            width = pixels.shape[1]
            widths[i] = width+2*MARGIN
            x[i, :, MARGIN:MARGIN+width] = pixels
            y[i, :len(encoded)] = [table[ch] for ch in encoded]
            if not training:
                ImageOps.expand(ImageOps.invert(body), 14, 255).save(dest/split/f"{i}.pgm")
            labels.write(f"{group}\t{font}\t{s}\n")
    np.savez(dest/f"{split}.npz", x=x, y=y, widths=widths)
    print(f"{split}: {n} samples", flush=True)


def generate(dest, train, dev, test, seed):
    dest.mkdir(parents=True, exist_ok=True)
    data = make_labels("dlname", train, dev, test, seed) + make_labels("dlcjk", train, dev, test, seed+1)
    if len(set(key(s) for _, _, s in data)) != len(data):
        raise ValueError("Normalized names overlap between the two corpora")
    alphabet = "".join(sorted(set("".join(s for split, _, s in data if split == "train"))))
    table = {c: i+1 for i, c in enumerate(alphabet+UNKNOWN_HAN+UNKNOWN_HANGUL)}  # zero is CTC blank
    rng = random.Random(seed+2)
    (dest/"alphabet.txt").write_text(alphabet, encoding="utf-8")
    print(f"{len(alphabet)} glyphs, {len(data)} names", flush=True)
    for split in ("train", "dev", "test"):
        rows = [(group, s, s) for bit, group, s in data if bit == split]
        save_samples(dest, split, rows, table, rng)
    for split, count, other_seed in (("unknown-dev", 300, 77), ("unknown-test", 300, 78), ("extra", 9000, 79)):
        rows = list(unknown_rows(split, count, set(alphabet), other_seed))
        save_samples(dest, split, rows, table, random.Random(other_seed))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--out", type=Path, default=Path("build/nicks"))
    p.add_argument("--train", type=int, default=24000, help="names per corpus")
    p.add_argument("--dev", type=int, default=600)
    p.add_argument("--test", type=int, default=600)
    p.add_argument("--seed", type=int, default=785)
    args = p.parse_args()
    generate(args.out, args.train, args.dev, args.test, args.seed)
