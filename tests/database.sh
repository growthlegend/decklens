#!/usr/bin/env bash
# No network or player API key. Keep all test data on an isolated volume.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
./decklens db status > "$tmp/status"
grep -Fq '200 ГиБ' "$tmp/status"
test ! -e "$XDG_DATA_HOME/decklens/players.sqlite3"
cat > "$tmp/players.jsonl" <<'JSONL'
{"name":"N o v a","tag":"#XYZ","clan":{"tag":"#ST1","name":"North Star"}}
{"name":"Nova","tag":"#XYZ","clan":{"tag":"#ST1","name":"North Star"}}
{"name":"Airon","tag":"#ABC"}
JSONL
if ./decklens db import "$tmp/players.jsonl" --reserve-gib 99999 2>"$tmp/error"; then exit 1; fi
grep -Fq 'Резерв' "$tmp/error"
test ! -e "$XDG_DATA_HOME/decklens/players.sqlite3"
./decklens db import "$tmp/players.jsonl" --reserve-gib 1
./decklens db status > "$tmp/status"
grep -Fq 'Игроков — 2' "$tmp/status"
grep -Fq 'Кланов — 1' "$tmp/status"
./decklens db find Nova 'North Star' | grep -F '#XYZ'
./decklens db find 'A i r o n' --no-clan | grep -F '#ABC'
if ./decklens db find 'Nova' --no-clan; then exit 1; fi
if ./decklens db import "$tmp/players.jsonl" --reserve-gib 0; then exit 1; fi
if ./decklens db sync --requests 0; then exit 1; fi
if ./decklens demo --db; then exit 1; fi
if ./decklens watch --video tests/frame.png --db; then exit 1; fi
test ! -e "$XDG_CONFIG_HOME/decklens/settings.json"
