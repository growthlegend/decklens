"""Contract for the synthetic OCR dataset. No API credentials or player data."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from nicknames import make_labels, key, categories


class DatasetTest(unittest.TestCase):
    def test_complete_comparison_requires_disjoint_labels_and_correct_counts(self):
        from evaluate_nicks import validate
        import tempfile
        with tempfile.TemporaryDirectory() as root:
            data = Path(root)
            (data / "train.tsv").write_text("latin\tFont\tA i ron\n")
            reserved = data / "test.tsv"
            reserved.write_text("hans\tFont\t星夜\n")
            sizes = {"train": 1, "test": 1}
            self.assertEqual(validate(data, sizes), 2)
            reserved.write_text("latin\tFont\taiRON\n")
            with self.assertRaisesRegex(ValueError, "overlap"):
                validate(data, sizes)
            reserved.write_text("")
            with self.assertRaisesRegex(ValueError, "expected"):
                validate(data, sizes)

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

    def test_extended_names_and_mixed_cjk(self):
        from styles import style_rows, mixed_rows, STYLES, EMOJI
        from nicknames import UNKNOWN_HAN, UNKNOWN_HANGUL, ALPHABETS
        known = set("".join(ALPHABETS.values()))
        seen = set()
        for split in ("train", "dev", "test"):
            rows = style_rows(400, len(seen), seen)
            self.assertEqual(set(g for g, _, _ in rows), set(STYLES))
            self.assertTrue(any(set(s) & set(EMOJI) for _, s, _ in rows))
            for group, text, encoded in rows:
                self.assertEqual(encoded, text[::-1] if group=="arabic" else text)
            mixed = mixed_rows(split, 300, known, seen)
            for _, text, encoded in mixed:
                self.assertTrue(UNKNOWN_HAN in encoded or UNKNOWN_HANGUL in encoded)
                self.assertNotEqual(text, encoded)
                self.assertTrue(any(c.isascii() or c in EMOJI for c in text))
            self.assertTrue(all(2 <= len(t) <= 16 for _, t, _ in rows+mixed))
        self.assertEqual(len(seen), 2100)

    def test_extra_training_never_reuses_dev_names(self):
        from styles import balance_rows
        reserved = {key(s) for _,_,s in make_labels("dlname", 600, 300, 300, 785)}
        rows = balance_rows(600, reserved.copy())
        self.assertTrue(all(key(s) not in reserved for _,s,_ in rows))
        self.assertEqual(len({key(s) for _,s,_ in rows}), 600)
        self.assertEqual(sum(group=="cyrillic" for group,_,_ in rows), 100)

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
