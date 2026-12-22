#!/usr/bin/env bash
# Four short H.264 broadcasts on loopback. No game API, settings or iPhone.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
viewer=
cleanup() {
    status=$?
    if [[ -n $viewer ]]; then
        kill -TERM "$viewer" 2>/dev/null || true
        wait "$viewer" 2>/dev/null || true
    fi
    if (( status )); then cat "$tmp"/*.log >&2 || true; fi
    rm -rf -- "$tmp"
}
trap cleanup EXIT
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
./build/ocr --replay-ppm > "$tmp/replay.ppm"
./build/ocr --cjk-ppm > "$tmp/cjk.ppm"
./build/ocr --cjk-replay-ppm > "$tmp/cjk-replay.ppm"
port=$((20000 + RANDOM))
listening() {
    grep -Eq "0100007F:$(printf '%04X' "$port") [^ ]+ 0A " /proc/net/tcp
}
if listening; then echo 'Test port is in use' >&2; exit 1; fi
./decklens watch --rtmp 127.0.0.1 --port "$port" --preview --debug-ocr > "$tmp/viewer.log" 2>&1 &
viewer=$!
await_listener() {
    # Connecting to probe the port would consume the one permitted RTMP session.
    for ((i=0;i<200;++i)); do
        kill -0 "$viewer"
        if listening; then return; fi
        sleep .05
    done
    echo 'Timed out waiting for RTMP listener' >&2
    return 1
}
publish() {
    await_listener
    timeout 15 ffmpeg -hide_banner -loglevel error -nostdin -re -loop 1 -framerate 10 -i "$1" \
        -t 2.5 -an -pix_fmt yuv420p -c:v libx264 -crf 22 -preset ultrafast -tune zerolatency \
        -g 10 -f flv "rtmp://127.0.0.1:$port/live/decklens" 2>> "$tmp/publisher.log"
}
publish tests/frame.png
publish "$tmp/replay.ppm"
publish "$tmp/cjk.ppm"
publish "$tmp/cjk-replay.ppm"
await_listener
grep -Fq 'OCR · бой · «Nova» / «North Star»' "$tmp/viewer.log"
grep -Fq 'OCR · повтор · «Nova» / «North Star»' "$tmp/viewer.log"
test "$(grep -Fc 'Распознано «Nova» / «North Star»  2:59' "$tmp/viewer.log")" -eq 2
grep -Fq 'OCR · бой · «星夜飛龍» / «白虎龙»' "$tmp/viewer.log"
grep -Fq 'OCR · повтор · «星夜飛龍» / «白虎龙»' "$tmp/viewer.log"
test "$(grep -Fc 'Распознано «星夜飛龍» / «白虎龙»  2:59' "$tmp/viewer.log")" -eq 2
test ! -e "$XDG_DATA_HOME/decklens"
echo 'RTMP live and replay HUDs in Latin and Chinese with three reconnects passed.'
