#!/usr/bin/env bash
# The automatic nickname model must be active in the actual scan command.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
./build/nick-eval tests/nicks samples assets/nick.bin > "$tmp/samples"
awk -F '\t' '
    $1=="unseen-han" && $8=="nick/han" && !$3 {han++; next}
    $1=="unseen-kor" && $8=="nick/kor" && !$3 {kor++; next}
    $7==1 && $8=="nick/ctc" {ok++; next}
    {print "Unexpected result", $0; exit 1}
    END {if (ok!=18 || han!=2 || kor!=2) exit 1}
' "$tmp/samples"
./build/nick-eval tests/nicks samples combined > "$tmp/combined"
awk -F '\t' '
    /^unseen-/ && $8=="nick/cjk" && $7==1 {hit++}
    END {if (hit!=4) {print "CJK full-name matches", hit+0, "of 4"; exit 1}}
' "$tmp/combined"
# A broken optional model must fall back locally, never abort an OCR session.
mkdir "$tmp/assets"
cp decklens "$tmp/"
head -c 1024 assets/nick.bin > "$tmp/assets/nick.bin"
"$tmp/decklens" scan tests/frame.png > "$tmp/without" 2> "$tmp/warning"
grep -Fq 'Распознано «Nova» / «North Star»' "$tmp/without"
grep -Fq 'Продолжаю с Tesseract' "$tmp/warning"
cp assets/nick.bin "$tmp/assets/nick.bin"
head -c 1024 assets/cjk.bin > "$tmp/assets/cjk.bin"
"$tmp/decklens" scan tests/frame.png --debug-ocr > "$tmp/ctc" 2> "$tmp/warning"
grep -Fq 'nick/ctc / ' "$tmp/ctc"
grep -Fq 'Редкие знаки прочитает Tesseract' "$tmp/warning"
for damaged in bad-header trailing; do
    cp assets/nick.bin "$tmp/damaged"
    if [[ $damaged == bad-header ]]; then
        printf 'BADMODEL' | dd of="$tmp/damaged" conv=notrunc status=none
    else
        printf '!' >> "$tmp/damaged"
    fi
    if ./build/nick-eval tests/nicks samples "$tmp/damaged" > /dev/null 2>&1; then
        echo "Accepted damaged weights ($damaged)" >&2; exit 1
    fi
done
./decklens scan tests/frame.png --debug-ocr > "$tmp/auto"
grep -F 'nick/ctc / ' "$tmp/auto"
grep -F 'Распознано «Nova» / «North Star»' "$tmp/auto"
./decklens scan tests/spaced.png --debug-ocr > "$tmp/spaced"
grep -F 'Распознано «panda eyes» / «North Star»' "$tmp/spaced"
for layout in cjk cjk-replay; do
    ./build/ocr --"$layout"-ppm > "$tmp/$layout.ppm"
    ./decklens scan "$tmp/$layout.ppm" --debug-ocr > "$tmp/$layout"
    grep -F 'Распознано «星夜飛龍» / «白虎龙»  2:59' "$tmp/$layout"
    grep -Fq 'nick/ctc / clan/ctc' "$tmp/$layout"
done
grep -Fq 'OCR · бой' "$tmp/cjk"
grep -Fq 'OCR · повтор' "$tmp/cjk-replay"
# Synthetic replay after H.264 compression. The stem of the middle
# letter is faint, and CTC alone returns a bullet at 90+ confidence.
./decklens scan tests/weak-stem.png --debug-ocr > "$tmp/stem"
grep -F 'Распознано «Bmo» / «Nerds»' "$tmp/stem"
for opts in '--lang eng' '--no-nick-model'; do
    read -r -a flags <<< "$opts"
    ./decklens scan tests/frame.png "${flags[@]}" --debug-ocr > "$tmp/base"
    grep -Fq 'Распознано «Nova» / «North Star»' "$tmp/base"
    if grep -Fq 'nick/ctc' "$tmp/base"; then exit 1; fi
done
echo 'Automatic nickname model and Tesseract fallback passed.'
