#!/usr/bin/env python3
"""Measures whether the TAS Editor's Greenzone keeps up with the emulator while seeking.

The editor logs the lag of a frame in the update that follows the next frame. The emulator
thread does not wait for that update, so if it runs several frames between two updates, the
frames in between are left without lag info. This script seeks through a stretch of frames,
once at normal speed and once with Turbo Seek, and counts the frames whose lag is unknown.

It is a measurement, not a pass/fail test: the exit code is 0 unless the run itself breaks.
Without --gui it runs on Qt's offscreen platform, where painting costs next to nothing, so a
run in a real window (--gui) is the one that says what a user gets.
"""
import argparse
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from run_scenario import Client, TestFailure, collect_output, read_server_ready, stop_fceux, test_environment


def write_rom(path):
    """A 16 KiB NROM image that loops forever; enough for the emulator to run frames."""
    header = bytearray(b"NES\x1a" + bytes(12))
    header[4] = 1
    program = bytearray(16 * 1024)
    program[:3] = b"\x4c\x00\x80"  # JMP $8000
    program[-6:] = b"\x00\x80" * 3
    path.write_bytes(header + program)


def seek(client, process, target, turbo, timeout):
    """Seek to the target frame and wait for the editor to stop there."""
    started = time.monotonic()
    client.call("tas.seek", {"frame": target, "turbo": turbo})
    while True:
        status = client.call("tas.status")
        if status["seekTarget"] < 0 and status["paused"]:
            return status, time.monotonic() - started
        if process.poll() is not None:
            raise TestFailure("FCEUX exited during the seek")
        if time.monotonic() - started > timeout:
            raise TestFailure(f"Seek to frame {target} did not finish; status: {status!r}")
        time.sleep(0.05)


def measure(client, process, label, first, frames, turbo, timeout):
    target = first + frames
    status, seconds = seek(client, process, target, turbo, timeout)
    # The lag of the target frame itself is only logged once the next frame has run.
    counts = client.call("tas.greenzone", {"first": first, "last": target - 1})
    print(f"{label}: frames {first}..{target - 1} in {seconds:.1f} s ({frames / seconds:.0f} fps), "
          f"stopped at frame {status['frame']}", flush=True)
    print(f"{label}: lag unknown {counts['lagUnknown']} of {frames} "
          f"({100.0 * counts['lagUnknown'] / frames:.2f}%), lag yes {counts['lagYes']}, "
          f"lag no {counts['lagNo']}, savestates {counts['savestates']}", flush=True)
    if status["frame"] != target:
        print(f"{label}: NOTE the seek stopped {status['frame'] - target:+d} frames from its target", flush=True)
    return target


def run(args, root):
    config = root / "config"
    config.mkdir()
    (config / "fceux.cfg").write_text("SDL.Sound = 0\n", encoding="utf-8")
    if args.rom:
        rom = Path(args.rom).resolve()
    else:
        rom = root / "blank.nes"
        write_rom(rom)

    env = test_environment(args.gui)
    for key, directory in (("XDG_CONFIG_HOME", "xdg"), ("APPDATA", "appdata"), ("HOME", "home")):
        path = root / directory
        path.mkdir()
        env[key] = str(path)

    process = subprocess.Popen(
        [args.fceux, "--config-dir", str(config), "--test-server-port", "0"],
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
        client.call("rom.load", {"path": str(rom)})
        client.call("emu.setExecution", {"mode": "realtime", "paused": True})
        # A seek stops at the end of the movie, so the movie has to cover both runs.
        opened = client.call("tas.open", {"frames": args.normal_frames + args.turbo_frames + 100})
        print(f"TAS Editor open on {rom.name}, movie has {opened['movieFrames']} frames, "
              f"platform: {'window' if args.gui else 'offscreen'}", flush=True)

        frame = client.call("tas.status")["frame"]
        frame = measure(client, process, "normal speed", frame, args.normal_frames, False,
                        60 + args.normal_frames / 20)
        measure(client, process, "turbo seek  ", frame, args.turbo_frames, True, 600)
        completed = True
        return 0
    finally:
        if not stop_fceux(process, client):
            print("NOTE: FCEUX did not quit on request and was terminated", flush=True)
        if not completed:
            while not lines.empty():
                print(lines.get_nowait(), file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--fceux", required=True, help="fceux binary built with FCEU_TEST_SERVER")
    parser.add_argument("--rom", help="ROM to run; a blank ROM is generated when omitted")
    parser.add_argument("--normal-frames", type=int, default=600, help="frames to seek at normal speed")
    parser.add_argument("--turbo-frames", type=int, default=20000, help="frames to seek with Turbo Seek")
    parser.add_argument("--gui", action="store_true", help="run in a real window instead of offscreen")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="fceux-tas-greenzone-") as directory:
        return run(args, Path(directory))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, TestFailure) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
