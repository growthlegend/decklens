"""Additional fictional strings for decorated, mixed and shaped scripts."""
import random
from nicknames import (LATIN, CYR, HANS, HANT, KANA, HANGUL, WORDS, SYMBOLS,
                       key, label, unknown_rows)

EMOJI = "✨❤⚡❄⭐⚜❣✌☘☠👑🔥⚔💀💎🌙🐉😈⚽🎯🦋🌟🍀😎😂💔🌹💕🏆"
ACCENTED = "áéíóúñüçöäøàèìòùâêîôûãõåæëïýčšğŽŁńęźćıİßşăřŷőű"
ARABIC = "ابتثجحخدذرزسشصضطظعغفقكلمنهويءأإؤئىةآ"
THAI_HEAD = "กขคงจฉชซญดตถทธนบปผพฟภมยรลวศษสหอฮ"
THAI_END = "ากนมลรดบยวอ"
SMALL_KANA = "っぁぃぅぉゔがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽゃゅょヂヅァィゥェォ"
STYLES = ("words", "accented", "ornaments", "emoji", "east-emoji",
          "kana", "arabic", "thai", "bilingual", "separated")


def style_label(rng, group):
    def letters(pool, lo, hi):
        return "".join(rng.choices(pool, k=rng.randint(lo, hi)))

    def word(lang):
        s = rng.choice(WORDS[lang].split())
        return rng.choice((s, s.title(), s.upper(), letters(LATIN if lang=="latin" else CYR, 3, 6)))

    if group == "arabic":
        parts = "نور نجم ملك صقر برق بطل أسد شمس قمر سيف نار ثلج موج ورد".split()
        text = rng.choice((rng.choice(parts), letters(ARABIC, 2, 5)))
        return text + rng.choice((" ", "")) + letters(ARABIC, 2, 5)
    if group == "thai":
        return "".join(rng.choice(THAI_HEAD)+rng.choice(THAI_END) for _ in range(rng.randint(2, 5)))
    if group == "accented":
        return letters(LATIN, 1, 3)+letters(ACCENTED+ACCENTED.upper(), 1, 3)+letters(LATIN, 1, 4)
    if group == "kana":
        return letters(KANA+SMALL_KANA*3, 3, 8)
    if group == "bilingual":
        a, b = word("cyrillic"), word("latin")
        a, b = rng.choice(((a, b), (b, a)))
        return a + rng.choice((" ", " × ", "_", "-", "", "|")) + b
    lang = rng.choice(("latin", "cyrillic"))
    s = word(lang)
    if group == "words":
        return s + rng.choice((" ", " ", "_", "", "-")) + word(lang)
    if group == "separated":
        return " ".join((s + letters("0123456789", 1, 2))[:7])
    if group == "ornaments":
        signs = SYMBOLS + ":$?*’°®¥©^%&'~="
        return rng.choice(signs) + s + rng.choice(signs) + rng.choice(("", str(rng.randrange(100))))
    if group == "east-emoji":
        s = letters(rng.choice((HANS, HANT, KANA, HANGUL)), 2, 6)
    mark = rng.choice(EMOJI)
    gap = rng.choice((" ", "", ""))
    return rng.choice((s+gap+mark, mark+gap+s, mark+s+mark, s+mark+str(rng.randrange(100))))


def style_rows(count, seed, seen):
    rng = random.Random(seed)
    rows = []
    for i in range(count):
        group = STYLES[i % len(STYLES)]
        for _ in range(500):
            s = style_label(rng, group)
            normalized = key(s)
            if 2 <= len(s) <= 16 and normalized not in seen:
                break
        else:
            raise ValueError(f"Too many collisions in {group}")
        seen.add(normalized)
        # CTC reads left to right. The Arabic examples contain RTL letters
        # and spaces only, so their glyph order is the reverse of logical order.
        rows.append((group, s, s[::-1] if group=="arabic" else s))
    return rows


def mixed_rows(split, count, known, seen):
    source, seed = {"train": ("extra", 151), "dev": ("unknown-dev", 152),
                    "test": ("unknown-test", 153)}[split]
    rng = random.Random(seed)
    rows = []
    for group, text, encoded in unknown_rows(source, count*2, known, seed):
        extra = rng.choice(("".join(rng.choices(LATIN, k=rng.randint(2, 4))),
                            rng.choice(EMOJI), str(rng.randrange(1000))))
        gap = rng.choice(("", " ", "", "_"))
        left, right = rng.choice(((extra+gap, ""), ("", gap+extra), ("[", "]"), ("★", "☆")))
        if left == "★" and right == "☆":
            right = str(rng.randrange(100))
        s = left+text+right
        if key(s) in seen:
            continue
        seen.add(key(s))
        rows.append(("mixed-"+group, s, left+encoded+right))
        if len(rows) == count:
            return rows
    raise ValueError("Too many repeated mixed names")


def balance_rows(count, seen):
    """Expand only the training split, keeping all existing validation sets."""
    rng = random.Random(183)
    groups = ("latin", "cyrillic", "greek", "mixed", "accented", "arabic")
    rows = []
    for i in range(count):
        group = groups[i % len(groups)]
        for _ in range(500):
            s = (style_label if group in STYLES else label)(rng, group)
            normalized = key(s)
            if 2 <= len(s) <= 16 and normalized not in seen:
                break
        else:
            raise ValueError(f"Too many collisions in {group}")
        seen.add(normalized)
        rows.append((group, s, s[::-1] if group=="arabic" else s))
    return rows
