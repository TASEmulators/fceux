#!/usr/bin/env python3
"""Runs tests/gui/lua_ui_test.lua inside FCEUX and checks the markers it writes.

The script is started with --loadlua before any ROM is loaded, which covers
widget access from the GUI thread and callback delivery by the GUI timer. The
harness then loads a ROM in realtime mode so the script continues on the
emulator thread, where widget calls must release the emulator lock.
"""
import argparse
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from run_scenario import Client, TestFailure, collect_output, read_server_ready, stop_fceux, test_environment

SKIP = 77
HERE = Path(__file__).resolve().parent


def write_rom(path):
    """A 16 KiB NROM image that loops forever; enough for the emulator to run frames."""
    header = bytearray(b"NES\x1a" + bytes(12))
    header[4] = 1
    program = bytearray(16 * 1024)
    program[:3] = b"\x4c\x00\x80"  # JMP $8000
    program[-6:] = b"\x00\x80" * 3
    path.write_bytes(header + program)


def read_markers(path):
    if not path.exists():
        return []
    return [line.rstrip("\n") for line in path.read_text(encoding="utf-8").splitlines()]


def wait_for(path, expected, timeout, process):
    """Wait until every expected marker line is present; fail on a *_FAIL line."""
    deadline = time.monotonic() + timeout
    while True:
        markers = read_markers(path)
        failures = [m for m in markers if m.startswith(("SETUP_FAIL", "FRAME_FAIL"))]
        if failures:
            raise TestFailure("Lua script reported: " + "; ".join(failures))
        if all(marker in markers for marker in expected):
            return markers
        if process.poll() is not None:
            raise TestFailure("FCEUX exited before the script finished; markers: " + repr(markers))
        if time.monotonic() > deadline:
            missing = [m for m in expected if m not in markers]
            raise TestFailure(f"Timed out waiting for {missing}; markers so far: {markers}")
        time.sleep(0.05)


def run(fceux, root):
    config = root / "config"
    config.mkdir()
    (config / "fceux.cfg").write_text("SDL.Sound = 0\n", encoding="utf-8")
    rom = root / "blank.nes"
    write_rom(rom)
    script = root / "lua_ui_test.lua"
    shutil.copy(HERE / "lua_ui_test.lua", script)
    shutil.copy(HERE / "lua_ui_test.ui", root / "lua_ui_test.ui")
    result = root / "result.txt"

    env = test_environment(False)
    env["FCEUX_LUA_UI_RESULT"] = str(result)
    for key, directory in (("XDG_CONFIG_HOME", "xdg"), ("APPDATA", "appdata"), ("HOME", "home")):
        path = root / directory
        path.mkdir()
        env[key] = str(path)

    process = subprocess.Popen(
        [fceux, "--config-dir", str(config), "--test-server-port", "0", "--loadlua", str(script)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
        env=env,
    )
    lines = queue.Queue()
    threading.Thread(target=collect_output, args=(process.stdout, lines), daemon=True).start()
    client = None
    completed = False
    try:
        server = read_server_ready(process, lines, 30)
        client = Client(server["port"], server["token"])

        markers = wait_for(result, ["SETUP_OK"], 20, process)
        if markers and markers[0].startswith("SKIP"):
            print(markers[0], flush=True)
            completed = True
            return SKIP

        # Callbacks queued before any ROM runs arrive through the GUI timer.
        wait_for(result, ["CLICK 1 apply", "VALUE 5", "UI_FILE_CLICK"], 10, process)
        print("PASS: dialog built and GUI-thread callbacks delivered", flush=True)

        client.call("rom.load", {"path": str(rom)})
        client.call("emu.setExecution", {"mode": "realtime", "paused": False})
        wait_for(result, ["FRAME_OK", "CLICK 2 apply", "VALUE 9", "MEMHOOK_BLOCKED true",
                          "UPDATE_THREAD true", "UPDATES_RAN", "ASYNC_CLICK_THREAD true", "CLICK 3 apply",
                          "HIDDEN", "DONE 3 9 false", "FRAMEADVANCE_BLOCKED true"], 30, process)
        print("PASS: emulator-thread widget access, GUI-thread update and synchronous callbacks", flush=True)
        print("PASS: illegal operations (frameadvance in callback, ui in memory hook) are rejected", flush=True)

        # A callback error must stop the script (reported on stderr) and leave FCEUX running.
        deadline = time.monotonic() + 20
        while True:
            try:
                line = lines.get(timeout=max(0.01, deadline - time.monotonic()))
            except queue.Empty:
                raise TestFailure("Callback error was not reported before the timeout")
            if "intentional error from lua_ui_test.lua" in line:
                break
        time.sleep(0.5)
        if process.poll() is not None:
            raise TestFailure("FCEUX exited after the callback error")
        client.call("presentation.status")
        print("PASS: callback error stops the script without crashing", flush=True)
        completed = True
        return 0
    finally:
        stop_fceux(process, client)
        if not completed:
            while not lines.empty():
                print(lines.get_nowait(), file=sys.stderr)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--fceux", required=True)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="fceux-lua-ui-") as directory:
        return run(args.fceux, Path(directory))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, TestFailure) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
