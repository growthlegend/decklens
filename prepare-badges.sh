#!/usr/bin/env bash
# Optional. Download public generic badges once. No game key or account information.
set -euo pipefail
cd "$(dirname "$0")"
if [[ ! -x ./decklens ]]; then printf '%s\n' 'Сначала выполни make.' >&2; exit 1; fi
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
curl --fail --show-error --silent --proto '=https' --max-time 45 \
  'https://royaleapi.github.io/cr-api-data/json/alliance_badges.json' -o "$work/catalog.json"
git clone --depth=1 --filter=blob:none --sparse https://github.com/RoyaleAPI/cr-api-assets.git "$work/assets"
git -C "$work/assets" sparse-checkout set badges
./decklens badges "$work/catalog.json" "$work/assets/badges"
if [[ ${1:-} == --bench ]]; then
    make build/badge-bench
    ./build/badge-bench "$work/catalog.json" "$work/assets/badges"
fi
