"""Generate individual Han and Hangul training glyphs from open Noto fonts."""
from pathlib import Path
import numpy as np
from render_nicks import face

DATA = Path("build/nicks")
HAN = range(0x4e00, 0x9fa6)
KOREAN = range(0xac00, 0xd7a4)


def render_glyphs(font, alphabet):
    # Use the same em square across glyphs. Tight line cropping in Vision
    # changes it a little, so add random translations and scaling in training.
    out = np.zeros((len(alphabet), 56, 56), dtype=np.uint8)
    missing = font.getmask(chr(0x10ffff))
    sentinel = bytes(missing)
    for i, cp in enumerate(alphabet):
        mask, (x, y) = font.getmask2(chr(cp))
        w, h = mask.size
        raw = bytes(mask)
        if not mask.getbbox() or (mask.size == missing.size and raw == sentinel):
            raise ValueError(f"No glyph for U+{cp:04X} in {font.getname()}")
        y -= 16
        if cp in KOREAN:
            x += 2
        # Some strokes extend a pixel or two outside the em square.
        l, t = max(0, -x), max(0, -y)
        r, b = min(w, 56-x), min(h, 56-y)
        out[i, y+t:y+b, x+l:x+r] = np.frombuffer(raw, np.uint8).reshape(h, w)[t:b, l:r]
    return out


if __name__ == "__main__":
    DATA.mkdir(parents=True, exist_ok=True)
    for script, alphabet, regions in (("han", HAN, (2, 3, 0)), ("kor", KOREAN, (1,))):
        glyphs = []
        for weight in ("Bold", "Regular"):
            for region in regions:
                font = face(f"NotoSansCJK-{weight}.ttc", region)
                glyphs.append(render_glyphs(font, alphabet))
                print(font.getname(), len(alphabet), flush=True)
        np.save(DATA / f"{script}.npy", np.stack(glyphs))
