"""Summarize C++ nickname evaluations without averaging over missing samples."""
from argparse import ArgumentParser
from collections import defaultdict
from pathlib import Path
from statistics import median


def rows(file):
    results = []
    for line in Path(file).read_text(encoding="utf-8").splitlines():
        script, target, guess, confidence, micros, correct, exact = line.split("\t")[:7]
        results.append((script, target, guess, int(confidence), int(micros), int(correct), int(exact)))
    if not results:
        raise ValueError(f"No results in {file}")
    return results


def report(samples, reference):
    if reference and [r[:2] for r in reference] != [r[:2] for r in samples]:
        raise ValueError("Mismatched reference samples")
    categories = defaultdict(list)
    for i, row in enumerate(samples):
        categories[row[0]].append(i)
    print("group         n   exact   key    median ms" + ("    base key  gains  losses" if reference else ""))
    categories["all"] = list(range(len(samples)))
    for group, ids in categories.items():
        total = len(ids)
        correct = sum(samples[i][5] for i in ids)
        exact = sum(samples[i][6] for i in ids)
        timing = median(samples[i][4] for i in ids)/1000
        print(f"{group:12} {total:4}  {exact/total:6.1%} {correct/total:6.1%} {timing:9.2f}", end="")
        if reference:
            base = sum(reference[i][5] for i in ids)
            gains = sum(samples[i][5] and not reference[i][5] for i in ids)
            losses = sum(not samples[i][5] and reference[i][5] for i in ids)
            print(f"     {base/total:6.1%} {gains:6} {losses:7}", end="")
        print()


if __name__ == "__main__":
    parser = ArgumentParser()
    parser.add_argument("result", type=Path)
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    report(rows(args.result), rows(args.reference) if args.reference else None)
