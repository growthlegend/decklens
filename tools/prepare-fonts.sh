#!/usr/bin/env bash
# Open fonts for local training only. No installation or system configuration.
set -euo pipefail
cd "$(dirname "$0")/.."
dest=build/ocr-fonts
mkdir -p "$dest"
work=$(mktemp -d "$dest/.tmp-XXXXXX")
trap 'rm -rf -- "$work"' EXIT
base=https://raw.githubusercontent.com
cjk=$base/notofonts/noto-cjk/f8d157532fbfaeda587e826d4cd5b21a49186f7c/Sans/OTC
fonts=$base/google/fonts/ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9/ofl
fetch_font() {
    local file=${1##*/} hash=$2
    if printf '%s  %s\n' "$hash" "$dest/$file" | sha256sum --status -c -; then return; fi
    curl -fsSLg --retry 2 --max-time 180 --proto '=https' --proto-redir '=https' \
        "$1" -o "$work/$file"
    printf '%s  %s\n' "$hash" "$work/$file" | sha256sum -c -
    mv -f -- "$work/$file" "$dest/$file"
}
fetch_font "$cjk/NotoSansCJK-Bold.ttc" faa5f3656a78b2e2d450d27fe8382c778bc2b6bb5ea29c986664a6a435056ceb
fetch_font "$cjk/NotoSansCJK-Regular.ttc" b76b0433203017ca80401b2ee0dd69350349871c4b19d504c34dbdd80541690a
fetch_font "$fonts/notosans/NotoSans[wdth,wght].ttf" bfb7bb691513f12e734dc346c03a03f784912432d7e3fa8e56efcf906fe86b3d
fetch_font "$fonts/russoone/RussoOne-Regular.ttf" bc0abcc660bd8b7ad3000ecb2898a27c58a29a50f7ec81652fa12e75148d09df
fetch_font "$fonts/lilitaone/LilitaOne-Regular.ttf" f5b641c45c69d772ee4eda687bc9fda411d5cad6b0b45371491da4580cbc8d59
fetch_font "$fonts/rubik/Rubik[wght].ttf" 1b3a7437ba2af80e465e773ed60c5036d1ba6ace492d89046dbcf18fb31e4e88
fetch_font "$fonts/exo2/Exo2[wght].ttf" 205a448676a2586f9c57c25f3d5c58ca8db7e6cf5edf7506783a010c6fe2bfb5
fetch_font "$fonts/notoemoji/NotoEmoji[wght].ttf" de6c18832938afc99caf132b39d6a30a19bac7f2e812e28db2535b4608d27551
fetch_font "$fonts/notosansarabic/NotoSansArabic[wdth,wght].ttf" 63111b5b2e074dd48cc67692e0a2726d86ee94c1c37fe8598257b7b4e87e869e
fetch_font "$fonts/notosansthai/NotoSansThai[wdth,wght].ttf" 5a1c559bb539583c8a1fd99d1c5b9491e5e14478c9cd2bd0970d5c3096cc9ef8
