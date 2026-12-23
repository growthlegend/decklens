#!/usr/bin/env bash
# Decode a compressed portrait stream with black borders through the real CLI.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
compress() {
    ffmpeg -hide_banner -loglevel error -loop 1 -framerate 10 -i "$1" \
        -t 1.8 -vf 'scale=590:1280,pad=720:1280:(ow-iw)/2:0:black' \
        -pix_fmt yuv420p -c:v libx264 -crf 26 -preset fast "$2"
}
compress tests/frame.png "$tmp/frame.mp4"
./decklens watch --video "$tmp/frame.mp4" --lang eng --debug-ocr | tee "$tmp/result"
# Eighteen frames at 10 fps should supply at least five readings, including
# the first one. A single correct OCR result cannot pass the tracker.
readings=$(grep -c '^OCR · бой · ' "$tmp/result" || true)
if (( readings < 5 )); then
    printf 'Only %s of 18 frames reached OCR successfully.\n' "$readings" >&2
    exit 1
fi
grep -Fq 'Распознано «Nova» / «North Star»  2:59' "$tmp/result"
./build/ocr --gold-ppm > "$tmp/gold.ppm"
compress "$tmp/gold.ppm" "$tmp/gold.mp4"
./decklens watch --video "$tmp/gold.mp4" --debug-ocr | tee "$tmp/gold"
grep -Fq 'Распознано «Nova» / «North Star»  2:59' "$tmp/gold"
# Count missing or mismatched frames as failures in the offline benchmark.
cp build/hud-eval "$tmp/"
ln -s "$PWD/assets" "$tmp/assets"
for ((i=0;i<readings;i++)); do
    printf 'gold\tlive\tNova\tNorth Star\n'
done > "$tmp/labels.tsv"
"$tmp/hud-eval" "$tmp/gold.mp4" "$tmp/labels.tsv" > "$tmp/ratings.tsv"
awk -F '\t' '$8!=1 {exit 1}' "$tmp/ratings.tsv"
test ! -e "$XDG_DATA_HOME/decklens"
