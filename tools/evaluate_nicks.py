"""Audit the complete synthetic dataset and run the shipping C++ recognizer."""
from argparse import ArgumentParser
from pathlib import Path
import subprocess

from nicknames import key
from score_nicks import report, rows

SIZES = {"train": 48000, "extra": 9000, "balance-train": 48000,
         "styles-train": 50000, "mixed-train": 18000}
for split in ("dev", "test"):
    SIZES.update({split: 1200, "styles-"+split: 1000, "unknown-"+split: 300, "mixed-"+split: 450})


def validate(data, sizes=SIZES):
    seen = set()
    for part, count in sizes.items():
        labels = (data / (part+".tsv")).read_text(encoding="utf-8").splitlines()
        if len(labels) != count:
            raise ValueError(f"{part}: expected {count} labels, found {len(labels)}")
        for i, line in enumerate(labels, 1):
            _, _, text = line.split("\t")
            normalized = key(text)
            if not normalized or normalized in seen:
                raise ValueError(f"{part}:{i}: empty name or overlap with a previous normalized label")
            seen.add(normalized)
    return len(seen)


def evaluate(args, method):
    args.out.mkdir(exist_ok=True, parents=True)
    file = args.out / f"{args.split}-{method}.tsv"
    tmp = file.with_suffix(".tmp")
    with tmp.open("w", encoding="utf-8") as stream:
        for prefix in ("", "styles-", "unknown-", "mixed-"):
            part = prefix + args.split
            command = ["./build/nick-eval", args.data, part, method]
            if method == "combined":
                command.append(args.weights)
            print(f"{part} / {method}", flush=True)
            result = subprocess.run(command, check=True, stdout=subprocess.PIPE, encoding="utf-8")
            if len(result.stdout.splitlines()) != SIZES[part]:
                raise ValueError(f"{part}: incomplete report")
            stream.write(result.stdout)
    samples = rows(tmp)
    tmp.replace(file)
    return samples


if __name__ == "__main__":
    parser = ArgumentParser()
    parser.add_argument("--data", type=Path, default=Path("build/nicks"))
    parser.add_argument("--out", type=Path, default=Path("build/evaluation"))
    parser.add_argument("--weights", type=Path, default=Path("assets/nick.bin"))
    parser.add_argument("--split", choices=("dev", "test"), default="test")
    parser.add_argument("--baseline", action="store_true", help="also measure automatic Tesseract")
    args = parser.parse_args()
    print(f"{validate(args.data)} distinct normalized names")
    if not args.weights.with_name("cjk.bin").is_file():
        parser.error("cjk.bin is required next to the line model for a full evaluation")
    current = evaluate(args, "combined")
    baseline = evaluate(args, "tesseract") if args.baseline else None
    report(current, baseline)
