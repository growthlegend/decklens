"""Generate fictional multiplayer nicknames. No screenshots or personal data."""
import random
import string
import unicodedata

LATIN = string.ascii_letters
CYR = "абвгдеёжзийклмнопрстуфхцчшщъыьэюя"
GREEK = "αβγδεζηθικλμνξοπρστυφχψω"
HANS = ("龙风云战王者天下无双黑白星夜神剑小大蓝红海火冰雷电光明暗影天梦雪花雨月飞空心"
        "阿少年一二三四五六七八九十千万能流沙幻爱猫熊兔鱼狐超强卫狂铁魔法师精灵巨人皇家荣耀"
        "部落冲突之子行零点国队长久守护极暴虎狼骑士圣北南山破浪寒春秋水风")
HANT = ("龍風雲戰王者天下無雙黑白星夜神劍小大藍紅海火冰雷電光明暗影天夢雪花雨月飛空心"
        "阿少年一二三四五六七八九十千萬能流沙幻愛貓熊兔魚狐超強衛狂鐵魔法師精靈巨人皇家榮耀"
        "部落衝突之子行零點國隊長久守護極暴虎狼騎士聖北南山破浪寒春秋水風")
KANA = ("あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをん"
        "アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲン"
        "ガギグゲゴザジズゼゾダデドバビブベボパピプペポッャュョー")
KANJI = "空月光影花雪夢風海夜神桜星火水黒白龍猫一大天王子戦忍侍雷山赤青最強人剣士勇"
HANGUL = ("빛별하늘바람달구름불꽃기사왕자고양이늑대토끼곰호랑용얼음검은눈보라파란붉태산수"
          "민준도윤서우지현작영웅한강천사신그림재성공주의전설귀여운살아무적선생님가나우리번개")
SYMBOLS = "★☆♥×+[]-_.#!|@~=<>/()♠♦•♪"
ACCENTS = "áéíóúñüçöäø"
WEST = ("latin", "cyrillic", "greek", "mixed", "spaced", "symbols")
EAST = ("hans", "hant", "japanese", "korean", "mixed-cjk", "symbols-cjk")
WORDS = {
    "latin": "cloud ghost dawn rune crown rocket sage dusk knight light blade queen nova dark spark lion fox storm max wolf panda fire",
    "cyrillic": "луна волк кот воин гром тень буря лис свет снег лёд страж луч сокол звезда север небо тигр герой цвет",
    "greek": "λυκος ηλιος θεος αλφα νικη σκια φως αρης αυγη αστρο αετος δελτα",
    "hans": "王者 星夜 雷电 天空 小猫 白虎 狂风 冰雪 暴雨 无双 火龙 战士 荣耀 神剑 明月",
    "hant": "王者 星夜 雷電 天空 小貓 白虎 狂風 冰雪 暴雨 無雙 火龍 戰士 榮耀 神劍 明月",
    "japanese": "サクラ カイ ソラ ユキ ヒカリ ツキ そら ねこ はな かぜ こおり 忍者 桜花 黒猫",
    "korean": "하늘 별빛 구름 눈보라 불꽃 달빛 고양이 늑대 호랑이 기사 왕자 번개 용사 전설"
}
ALPHABETS = {"latin": LATIN + ACCENTS, "cyrillic": CYR + CYR.upper(),
             "greek": GREEK + GREEK.upper() + "ς", "hans": HANS, "hant": HANT,
             "japanese": KANA + KANJI, "korean": HANGUL}


def key(name):
    return "".join(unicodedata.normalize("NFKC", name).casefold().split())


def categories(model):
    return {"dlname": WEST, "dlcjk": EAST}[model]


def label(rng, group):
    def part(script, short=False):
        east = script in EAST
        if rng.random() < .34:
            text = rng.choice(WORDS[script].split())
            return rng.choice((text, text.upper(), text.title())) if not east else text
        length = rng.randint(2 if short else 3, 4 if short else 6 if east else 10)
        return "".join(rng.choices(ALPHABETS[script], k=length))

    if group == "spaced":
        s = part(rng.choice(WEST[:3]))
        return " ".join(s[:rng.randint(4, 8)])
    if group in ("mixed", "mixed-cjk"):
        other = rng.choice(("cyrillic", "greek") if group == "mixed" else EAST[:4])
        parts = [part("latin", True), part(other, True)]
        rng.shuffle(parts)
        return rng.choice(("", " ", "×", "_")).join(parts)
    if group in ("symbols", "symbols-cjk"):
        s = part(rng.choice(WEST[:3] if group == "symbols" else EAST[:4]))
        left, right = rng.choice((("★", "☆"), ("[", "]"), ("♥", "♥"), ("+", "×"),
                                  (rng.choice(SYMBOLS), rng.choice(SYMBOLS))))
        return left + s + right
    text = part(group)
    if rng.random() < .45:
        text += rng.choice((" ", "", "-", "_", " ")) + part(group, True)
    elif rng.random() < .55:
        text += rng.choice((" ", "", "")) + str(rng.randrange(1, 1000))
    return text


def make_labels(model, train, dev, test, seed):
    """Deduplicate after case, compatibility and whitespace normalization."""
    rng = random.Random(seed)
    groups = categories(model)
    seen = {key(s) for s in ("Nova", "panda eyes", "A i r o n", "North Star")}
    out = []
    for split, count in (("train", train), ("dev", dev), ("test", test)):
        for i in range(count):
            group = groups[i % len(groups)]
            for _ in range(500):
                s = label(rng, group)
                norm = key(s)
                if 2 <= len(s) <= 16 and norm not in seen:
                    break
            else:
                raise ValueError(f"Too many collisions in {group}")
            seen.add(norm)
            out.append((split, group, s))
    return out


# These private-use labels are internal routing decisions, never player text.
UNKNOWN_HAN, UNKNOWN_HANGUL = "\ue001", "\ue002"


def unknown_rows(split, count, alphabet, seed):
    # No held-out character can be selected in a training example.
    residues = {"extra": (0, 1, 2), "unknown-dev": (3,), "unknown-test": (4,)}[split]
    rng = random.Random(seed)
    used = set()
    for i in range(count):
        hangul = i % 3 == 2
        group = "korean" if hangul else ("hant" if i%2 else "hans")
        target = UNKNOWN_HANGUL if hangul else UNKNOWN_HAN
        known = HANGUL if hangul else (HANS if group == "hans" else HANT) + KANA
        lo, hi = (0xac00, 0xd7a4) if hangul else (0x4e00, 0x9fa6)
        while True:
            size = rng.randint(2, 8)
            row = list(rng.choices(known, k=size))
            for pos in rng.sample(range(size), rng.choice((1, 1, 2, size))):
                cp = rng.randrange(lo, hi)
                while cp%5 not in residues or chr(cp) in alphabet:
                    cp = rng.randrange(lo, hi)
                row[pos] = chr(cp)
            text = "".join(row)
            if text not in used:
                break
        used.add(text)
        yield group, text, "".join(c if c in alphabet else target for c in text)
