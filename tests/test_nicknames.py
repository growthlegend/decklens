"""Contract for the synthetic OCR dataset. No API credentials or player data."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from nicknames import make_labels, key, categories


class DatasetTest(unittest.TestCase):
    def test_disjoint_reproducible_names(self):
        for model in ("dlname", "dlcjk"):
            first = make_labels(model, 180, 90, 90, 73)
            self.assertEqual(first, make_labels(model, 180, 90, 90, 73))
            keys = [key(s) for _, _, s in first]
            self.assertEqual(len(keys), 360)
            self.assertEqual(len(set(keys)), len(keys))
            for split in ("train", "dev", "test"):
                rows = [(group, s) for bit, group, s in first if bit == split]
                self.assertEqual(set(group for group, _ in rows), set(categories(model)))
                self.assertTrue(any(" " in s for _, s in rows))
                self.assertTrue(any(any(c in "★☆♥×+[]" for c in s) for _, s in rows))
                self.assertTrue(all(2 <= len(s) <= 16 and s.strip() == s for _, s in rows))

    def test_unknown_glyphs_are_held_out_by_character(self):
        from nicknames import unknown_rows, ALPHABETS, UNKNOWN_HAN, UNKNOWN_HANGUL
        known = set("".join(ALPHABETS.values()))
        seen = set()
        for split in ("extra", "unknown-dev", "unknown-test"):
            held_out = set()
            for group, text, encoded in unknown_rows(split, 600, known, 12):
                marker = UNKNOWN_HANGUL if group == "korean" else UNKNOWN_HAN
                self.assertIn(marker, encoded)
                self.assertEqual(encoded, "".join(c if c in known else marker for c in text))
                held_out.update(set(text) - known)
            self.assertTrue(held_out.isdisjoint(seen))
            seen.update(held_out)

    def test_scripts_are_present_in_every_split(self):
        for model, representatives in [("dlname", ["abcxyz", "абвдг", "αβγλδ"]),
                                        ("dlcjk", ["龙风云战", "龍風雲戰", "かさはアク", "빛별하늘"])]:
            data = make_labels(model, 600, 300, 300, 72)
            for split in ("train", "dev", "test"):
                pool = set("".join(s.lower() for bit, _, s in data if bit == split))
                for letters in representatives:
                    self.assertTrue(pool.intersection(letters), (model, split, letters))


if __name__ == "__main__":
    unittest.main()
