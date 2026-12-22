"""Append extra training groups without changing any original sample or ID."""
from pathlib import Path
import random

from styles import style_rows, mixed_rows, balance_rows
from nicknames import key, UNKNOWN_HAN, UNKNOWN_HANGUL
from render_nicks import save_samples

DATA = Path("build/nicks")


def extend(data):
    seen = set()
    for part in ("train", "dev", "test", "extra", "unknown-dev", "unknown-test"):
        for row in (data/f"{part}.tsv").read_text(encoding="utf-8").splitlines():
            seen.add(key(row.split("\t")[2]))
    base = (data/"alphabet.txt").read_text(encoding="utf-8")
    sets = {}
    for i, part in enumerate(("train","dev","test")):
        sets["styles-"+part] = style_rows(50000 if i==0 else 1000, 157+i, seen)
        sets["mixed-"+part] = mixed_rows(part, 18000 if i==0 else 450, set(base), seen)
    sets["balance-train"] = balance_rows(48000, seen)
    # Append only glyphs observed in the training split, after both reserved IDs.
    original = base+UNKNOWN_HAN+UNKNOWN_HANGUL
    extra = set("".join(s for k in ("styles-train","mixed-train") for _,_,s in sets[k]))
    suffix = "".join(sorted(extra-set(original)))
    table = {c: i+1 for i,c in enumerate(original+suffix)}
    (data/"extension.txt").write_text(suffix,encoding="utf-8")
    print(f"{len(suffix)} additional characters", flush=True)
    for i,(part,rows) in enumerate(sets.items()):
        unseen = set("".join(s for _,_,s in rows)) - set(table)
        if unseen:
            raise ValueError(f"{part} has unknown labels {unseen}")
        save_samples(data,part,rows,table,random.Random(163+i))


if __name__ == "__main__":
    extend(DATA)
