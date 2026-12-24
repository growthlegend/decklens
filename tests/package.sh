#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
out="$PWD/build/package"
archive=decklens-arch-x86_64.tar.gz
mkdir -p "$out"
# Only the two shipped models, no local training files, settings or player data.
tar -czf "$out/$archive" --transform='s,^,decklens/,' \
    decklens README.md ARCHITECTURE.md TRAINING.md assets/nick.bin assets/cjk.bin \
    badgeprints.json tests/{frame,noclan,spaced}.png \
    web/{sender,viewer}.html web/art/{0..7}.png
cd "$out"
sha256sum "$archive" > "$archive.sha256"
tar -xzf "$archive" -C "$tmp"
cd "$tmp/decklens"
for doc in README.md ARCHITECTURE.md TRAINING.md; do test -s "$doc"; done
for model in assets/nick.bin assets/cjk.bin; do
    digest=$(sha256sum "$model")
    grep -Fq "${digest%% *}" TRAINING.md
done
XDG_CONFIG_HOME="$tmp/config" ./decklens demo
XDG_CONFIG_HOME="$tmp/config" ./decklens scan tests/frame.png --debug-ocr > "$tmp/scan"
grep -Fq 'nick/ctc / ' "$tmp/scan"
grep -Fq 'Распознано «Nova» / «North Star»' "$tmp/scan"
