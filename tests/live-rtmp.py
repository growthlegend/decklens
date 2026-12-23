"""Send real H.264 over loopback to watch --live. Only the game API is a fixture."""
from contextlib import contextmanager
from http.client import HTTPConnection
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess as sub
import tempfile
import time

HOST = "127.0.0.1"
ROOT = Path(__file__).resolve().parents[1]


@contextmanager
def process(args, log, env):
    proc = sub.Popen(args, env=env, stdin=sub.DEVNULL, stdout=log, stderr=sub.STDOUT,
                     start_new_session=True)
    try:
        yield proc
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except sub.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
                proc.wait()


def await_listener(proc, port):
    # A connection probe would occupy the only RTMP stream.
    pattern = re.compile(f"0100007F:{port:04X} [^ ]+ 0A ")
    end = time.monotonic() + 10
    while proc.poll() is None and time.monotonic() < end:
        if pattern.search(Path("/proc/net/tcp").read_text()):
            return
        time.sleep(.05)
    raise RuntimeError("RTMP listener did not start")


def read_state(port, control):
    http = HTTPConnection(HOST, port, timeout=2)
    try:
        http.request("GET", control + "state")
        response = http.getresponse()
        assert response.status == 200
        return json.loads(response.read())
    finally:
        http.close()


def check_panel(deck, mode, tentative, cached):
    assert deck["name"] == "DeckLens" and deck["rate"] == "1/1", deck
    assert deck["tentative"] == int(tentative)
    assert deck["source"] == ("НЕ ПРОВЕРЕНО" if tentative else "ПРОГНОЗ")
    assert (deck["age"] >= 0) == cached
    age = f' · кэш {deck["age"]} с' if cached else ""
    assert deck["subtitle"] == mode + age, deck
    assert deck["cards"] == [{"title": f"Card {i+1}", "form": form}
                             for i, form in enumerate([0, 1, 0, 2, 0, 0, 0, 0])]
    text = json.dumps(deck, ensure_ascii=False)
    assert not any(name in text for name in ("Nova", "North Star", "星夜飛龍", "白虎龙", "#"))


def exercise(work):
    env = dict(os.environ, XDG_CONFIG_HOME=str(work / "config"), XDG_DATA_HOME=str(work / "data"))
    config = work / "config/decklens/settings.json"
    config.parent.mkdir(parents=True)
    config.write_text('{"royale":"offline"}')
    binary = work / "offline-live"
    shutil.copy2(ROOT / "build/offline-live", binary)
    for name in ("assets", "web", "badgeprints.json"):
        (work / name).symlink_to(ROOT / name)
    for sample in ("cjk", "cjk-replay"):
        with (work / f"{sample}.ppm").open("wb") as stream:
            sub.run([ROOT / "build/ocr", f"--{sample}-ppm"], stdout=stream, check=True, env=env)

    # Reserve two distinct ephemeral ports until just before starting the receiver.
    with socket.socket() as a, socket.socket() as b:
        a.bind((HOST, 0))
        b.bind((HOST, 0))
        port, web = a.getsockname()[1], b.getsockname()[1]
    receiver = [binary, "watch", "--live", "--tentative", "--me", "#OWN", "--db",
                "--reserve-gib", "1", "--rtmp", HOST, "--port", str(port),
                "--pip", "--pip-port", str(web), "--manual-sender", "--debug-ocr"]
    sample = ROOT / "tests/frame.png"
    cases = [
        (sample, "Классика", False, False,
         ["/clans?name=North%20Star&limit=400", "/clans/%23ST1/members", "/players/%23XYZ/battlelog"]),
        (sample, "Классика", True, True, ["/players/%23XYZ"]),
        (work / "cjk-replay.ppm", "Рейтинг", False, False, ["/players/%23OWN/battlelog"]),
        (work / "cjk.ppm", "Кубки", True, False, ["/players/%23EAST", "/players/%23EAST/battlelog"]),
    ]
    report = work / "receiver.log"
    with report.open("w") as log, process(receiver, log, env) as viewer:
        await_listener(viewer, port)
        control = re.findall(rf"http://127\.0\.0\.1:{web}(/[a-f0-9]+/[a-f0-9]+/)", report.read_text())[-1]
        for frame, mode, tentative, cached, expected in cases:
            assert read_state(web, control)["deck"] is None, "Stale cards survived a reconnect"
            start = report.stat().st_size
            publish = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-re",
                       "-loop", "1", "-framerate", "10", "-i", frame, "-t", "10", "-an",
                       "-pix_fmt", "yuv420p", "-c:v", "libx264", "-crf", "22", "-preset", "ultrafast",
                       "-tune", "zerolatency", "-g", "10", "-f", "flv", f"rtmp://{HOST}:{port}/live/decklens"]
            with process(publish, sub.DEVNULL, env) as sender:
                end = time.monotonic() + 12
                while sender.poll() is None and time.monotonic() < end:
                    state = read_state(web, control)
                    if state["deck"] or state["missed"]:
                        break
                    time.sleep(.04)
                else:
                    raise RuntimeError(f"No panel update for {mode}")
                assert not state["missed"], mode
                check_panel(state["deck"], mode, tentative, cached)
            await_listener(viewer, port)
            lines = report.read_bytes()[start:].decode()
            actual = re.findall("Fixture GET (.+)", lines)
            assert actual == expected, (actual, expected)
            print(f"{mode} / tentative={tentative} / cached={cached} / {len(actual)} requests / 8 cards")
        assert read_state(web, control)["deck"] is None


if __name__ == "__main__":
    os.umask(0o077)
    os.chdir(ROOT)
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        try:
            exercise(work)
        except Exception:
            log = work / "receiver.log"
            if log.exists():
                for line in log.read_text(errors="replace").splitlines():
                    if line.startswith(("OCR ·", "Fixture GET ", "Нет прогноза", "DeckLens", "Локальная база")):
                        print(line)
            raise
