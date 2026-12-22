#!/usr/bin/env bash
# Optional second pass for ambiguous nicknames. No screen data is uploaded.
set -euo pipefail
cd "$(dirname "$0")"
if (($# == 0)); then set -- eng rus; fi
mkdir -p models/best
work=$(mktemp -d models/.tmp-ocr.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for lang in "$@"; do
  [[ "$lang" =~ ^[a-z]{3}(_[a-z]{3})?$ ]] || { echo "Проверь код языка $lang" >&2; exit 1; }
  printf 'Tesseract best · %s\n' "$lang"
  curl -fsSL --retry 2 --max-time 180 --proto '=https' --proto-redir '=https' \
    "https://raw.githubusercontent.com/tesseract-ocr/tessdata_best/main/$lang.traineddata" \
    -o "$work/$lang.traineddata"
  # Check the model with the installed LSTM decoder before replacing an older file.
  tesseract tests/frame.png stdout --tessdata-dir "$work" --oem 1 -l "$lang" --psm 7 >/dev/null
done
for lang in "$@"; do mv -f -- "$work/$lang.traineddata" "models/best/$lang.traineddata"; done
echo 'Готово. Перезапусти DeckLens. Резервную модель можно отключить, переименовав папку models/best.'
