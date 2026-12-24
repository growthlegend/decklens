#!/usr/bin/env bash
# No network or player API key. Keep all test data on an isolated volume.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
expect_failure() {
    local hint=$1
    shift
    if ./decklens "$@" > "$tmp/output" 2> "$tmp/error"; then
        printf 'Unexpected success: %s\n' "$*" >&2
        exit 1
    fi
    grep -Fq -- "$hint" "$tmp/error" || { cat "$tmp/error" >&2; exit 1; }
}
./decklens db status > "$tmp/status"
grep -Fq '200 ГиБ' "$tmp/status"
test ! -e "$XDG_DATA_HOME/decklens/players.sqlite3"
cat > "$tmp/players.jsonl" <<'JSONL'
{"name":"N o v a","tag":"#XYZ","clan":{"tag":"#ST1","name":"North Star"}}
{"name":"Nova","tag":"#XYZ","clan":{"tag":"#ST1","name":"North Star"}}
{"name":"Airon","tag":"#ABC"}
JSONL
expect_failure 'Резерв' db import "$tmp/players.jsonl" --reserve-gib 99999
test ! -e "$XDG_DATA_HOME/decklens/players.sqlite3"
./decklens db import "$tmp/players.jsonl" --reserve-gib 1
./decklens db status > "$tmp/status"
grep -Fq 'Игроков — 2' "$tmp/status"
grep -Fq 'Кланов — 1' "$tmp/status"
./decklens db find Nova 'North Star' | grep -F '#XYZ'
./decklens db find 'A i r o n' --no-clan | grep -F '#ABC'
expect_failure 'Нет такого имени' db find 'Nova' --no-clan
expect_failure 'минимум 1 ГиБ' db import "$tmp/players.jsonl" --reserve-gib 0
expect_failure 'от 1 до 99999 запросов' db sync --requests 0
expect_failure '--db требует' demo --db
expect_failure '--db требует' watch --video tests/frame.png --db
expect_failure '--countries' db find Nova --countries
expect_failure '--countries' db sync --countries --me '#MYTAG'
expect_failure '--countries' db sync --countries --clan-tag '#CLAN'
expect_failure 'Проверь --mode' db sync --mode invalid
expect_failure 'с нулём #P9G0Y980' tag '#P9GOY980'
for bad in '{"name":"Wrong","tag":"#WWW"} junk' \
           '{"name":"Wrong","tag":"#WWW","seenAt":"yesterday"}' \
           '{"name":"Wrong","tag":"#WWW","clan":{"tag":"#AAA"}}' \
           '{"name":"Wrong\u0000Nick","tag":"#WWW"}' \
           '{"name":"Wrong","tag":"#WWW","clan":[]}' ; do
    printf '%s\n' '{"name":"ShouldRollBack","tag":"#TTT"}' "$bad" > "$tmp/bad.jsonl"
    expect_failure 'строки 2' db import "$tmp/bad.jsonl" --reserve-gib 1
done
printf '{"name":"Wrong","tag":"#WWW"}\0junk\n' > "$tmp/bad.jsonl"
expect_failure 'строки 1' db import "$tmp/bad.jsonl" --reserve-gib 1
expect_failure 'Нет такого имени' db find ShouldRollBack
./decklens db status | grep -Fq 'Игроков — 2'
test ! -e "$XDG_CONFIG_HOME/decklens/settings.json"
echo 'Database CLI tests passed.'
