#!/usr/bin/env python3
"""Run the real desktop application once per video/timing pair and save a baseline."""

import argparse
import hashlib
import json
import os
import platform
import queue
import socket
import subprocess
import sys
import tempfile
import threading
import time
from datetime import datetime, timezone
from pathlib import Path
from itertools import product

from presentation_capture import analyze_frames, analyze_profiler
from run_scenario import (
    Client, TestFailure, append_step_summary, collect_output, markdown_cell,
    read_server_ready, stop_fceux, test_environment,
)


ROOT = Path(__file__).resolve().parents[2]
DRIVERS = {0: "OpenGL", 1: "SDL", 2: "QPainter", 3: "Vulkan", 4: "QRhi"}
TIMINGS = {0: "Sleep", 3: "PreciseSleep", 2: "VideoVSync", 1: "TimerFD"}
RHI_BACKENDS = {0: "Auto", 1: "OpenGL", 2: "Vulkan", 3: "D3D11", 4: "D3D12", 5: "Metal", 6: "Null"}
BUILD_CONFIGS = ("Release", "Debug", "RelWithDebInfo", "MinSizeRel")


def application_candidates():
    name = "fceux.exe" if os.name == "nt" else "fceux"
    candidates = [
        *ROOT.glob(f"build/*/bin/*/{name}"),
        *ROOT.glob(f"build/*/bin/{name}"),
        ROOT / "build" / "bin" / name,
        ROOT / "build" / "src" / name,
        ROOT / "output" / name,
    ]
    return list(dict.fromkeys(path.resolve() for path in candidates if path.is_file()))


def verify_build(info, configuration):
    build = info.get("build")
    if not isinstance(build, dict) or not build.get("configuration"):
        raise TestFailure("Application does not report its build configuration; rebuild with current test tooling")
    actual = build["configuration"]
    if actual != configuration:
        raise TestFailure(f"Build configuration mismatch: requested {configuration}, application reports {actual}")
    return build


def select_application(configuration, executable=None, config_dir=None):
    candidates = [executable.resolve()] if executable else sorted(
        application_candidates(), key=lambda path: path.stat().st_mtime_ns, reverse=True,
    )
    if not candidates:
        raise TestFailure("No built application found; build a test-server-enabled application or pass --fceux")
    errors = []
    for candidate in candidates:
        try:
            info = discover(candidate, config_dir)
            verify_build(info, configuration)
            return candidate, info
        except (OSError, ValueError, TestFailure, subprocess.SubprocessError) as error:
            errors.append(f"{candidate}: {error}")
    raise TestFailure(f"No usable {configuration} application found (no cross-configuration fallback):\n"
                      + "\n".join(errors))


def result_directory(root, configuration, timestamp):
    return root / configuration / timestamp


def discover(executable, config_dir=None):
    command = [str(executable), "--test-discover"]
    if config_dir:
        command.extend(["--config-dir", str(config_dir)])
    result = subprocess.run(command, capture_output=True, text=True, timeout=30)
    if result.returncode:
        raise TestFailure(f"Application discovery failed ({result.returncode}): {result.stdout}\n{result.stderr}")
    for line in result.stdout.splitlines():
        if line.startswith("FCEUX_TEST_DISCOVERY "):
            info = json.loads(line.split(" ", 1)[1])
            if not info.get("profiler"):
                raise TestFailure("The application must be built with FCEU_PROFILER_ENABLE=ON")
            return info
    raise TestFailure("Application did not return discovery information; enable FCEU_TEST_SERVER in this build")


def most_recent_rom(config_dir):
    if not config_dir:
        raise TestFailure("No normal configuration found; specify its folder using --config-dir")
    source = Path(config_dir) / "fceux.cfg"
    for line in source.read_text(encoding="utf-8").splitlines():
        name, separator, value = line.partition("=")
        if separator and name.strip() == "SDL.RecentRom00":
            value = value.strip()
            if not value:
                raise TestFailure(f"{source}: the most recent ROM entry is empty")
            path = Path(value).expanduser().resolve()
            if not path.is_file():
                raise TestFailure(f"Most recently played ROM is missing: {path}")
            return path
    raise TestFailure(f"{source}: no most recently played ROM entry")


def supported_pair(info, driver, timing, video_vsync=True):
    if driver not in info["drivers"]:
        return "Video driver not built"
    if timing not in info["timings"]:
        return "Timing mechanism not supported by this platform"
    if driver == 2 and video_vsync:
        return "QPainter renderer VSync is unsupported (N/A); covered by the VSync-off case"
    if timing == 2 and not info["windowsVsync"]:
        if driver not in (0, 3, 4):
            return "Video VSync requires OpenGL, Vulkan or QRhi on this platform"
        if not video_vsync:
            return "Video VSync timing requires renderer VSync enabled on this platform"
    return None


def matrix_cases(timings, drivers=tuple(DRIVERS), rhi_backend=0, *, vsync_integer_only=False):
    integer_rates = (True,) if vsync_integer_only else (False, True)
    if vsync_integer_only:
        timings = (2,)
    for driver, timing, video_vsync, integer_rate in product(drivers, timings, (False, True), integer_rates):
        case = {
            "driverId": driver, "driver": DRIVERS[driver], "timingId": timing, "timing": TIMINGS[timing],
            "videoVsync": video_vsync, "integerFrameRate": integer_rate, "verdict": "FAIL",
            "measurementLevel": "paint" if driver == 2 else "submission",
            "rendererVsyncSupported": driver != 2,
            "testRole": "compatibility-responsiveness" if driver == 2 else "presentation",
        }
        if driver == 4:
            case.update(rhiBackendId=rhi_backend, rhiBackend=RHI_BACKENDS[rhi_backend])
        yield case


def case_configuration(driver, timing, settings):
    return (
        f"SDL.VideoDriver = {driver}\nSDL.EmuTimingMech = {timing}\n"
        f"SDL.RhiBackend = {settings.get('rhiBackendId', 0)}\n"
        f"SDL.VideoVsync = {int(settings['videoVsync'])}\n"
        f"SDL.Vsync = {int(settings['videoVsync'])}\n"
        f"SDL.IntFrameRate = {int(settings['integerFrameRate'])}\n"
        "SDL.TextOverlay.ShowFPS = 1\nSDL.TextOverlay.ShowFrameOutcomes = 1\n"
    )


def check_status(status, driver, timing, paused, settings=None):
    if status["driver"] != driver:
        raise TestFailure(f"Driver fallback: requested {driver}, actual {status['driver']}")
    if status["timing"] != timing:
        raise TestFailure(f"Timing fallback: requested {timing}, actual {status['timing']}")
    if not status["realtime"] or status["paused"] != paused:
        raise TestFailure(f"Unexpected execution state: {status}")
    if settings is not None:
        for key in ("videoVsync", "integerFrameRate"):
            if status.get(key) != settings[key]:
                raise TestFailure(f"Setting mismatch: {key}: requested {settings[key]}, actual {status.get(key)}")
        for key in ("fpsOverlay", "frameOutcomesOverlay"):
            if status.get(key) is not True:
                raise TestFailure(f"Required overlay not enabled: {key}")
    # Paused emulation intentionally uses timer pacing even with Video VSync selected.
    if timing == 2 and not paused and status["pacing"] != 2:
        raise TestFailure(f"Video VSync is not locked; actual pacing state {status['pacing']}")


def observe(client, seconds, driver, timing, paused, snapshots, verify_pacing=True, settings=None):
    deadline = time.monotonic() + seconds
    initial_frame = None
    while True:
        status = client.call("presentation.status")
        if verify_pacing:
            check_status(status, driver, timing, paused, settings)
        elif status["driver"] != driver or status["timing"] != timing:
            raise TestFailure(f"Unexpected driver/timing during warm-up: {status}")
        if initial_frame is None:
            initial_frame = status["emulatedFrames"]
        if paused and status["emulatedFrames"] != initial_frame:
            raise TestFailure("Emulated frame counter advanced while paused")
        snapshots.append(status)
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return
        time.sleep(min(0.25, remaining))


def capture_phase(client, path, seconds, driver, timing, paused, settings=None):
    snapshots = []
    before = client.call("presentation.status")
    check_status(before, driver, timing, paused, settings)
    client.call("profile.start", {"path": str(path)})
    deadline = time.monotonic() + 10
    while not client.call("profile.status")["ready"]:
        if time.monotonic() >= deadline:
            raise TestFailure("Profiler did not become ready")
        time.sleep(0.01)
    observe(client, seconds, driver, timing, paused, snapshots, settings=settings)
    files = client.call("profile.stop")
    after = client.call("presentation.status")
    check_status(after, driver, timing, paused, settings)
    delta = after["emulatedFrames"] - before["emulatedFrames"]
    iterations = after["emulationIterations"] - before["emulationIterations"]
    if paused and delta != 0:
        raise TestFailure(f"Emulation advanced {delta} frames during paused capture")
    if not paused and delta <= 0:
        raise TestFailure("Emulation did not advance during running capture")
    if iterations <= 0:
        raise TestFailure("Emulation thread made no progress")
    if before["emulationFps"] <= 0 or before["screenRefreshHz"] <= 0:
        raise TestFailure("The application did not report valid emulation and screen-refresh rates")
    expected_period = max(1 / before["emulationFps"], 1 / before["screenRefreshHz"])
    frames = analyze_frames(files["frames"], expected_period)
    profiler = analyze_profiler(files["capture"])
    if frames["durationSeconds"] < seconds * 0.9 or profiler["durationSeconds"] < seconds * 0.9:
        raise TestFailure("Capture did not cover the requested measurement interval")
    return {
        "before": before, "after": after, "statusSamples": snapshots,
        "emulatedFrameDelta": delta, "emulationIterationDelta": iterations,
        "frames": frames, "profiler": profiler,
        "capture": Path(files["capture"]).name, "frameTrace": Path(files["frames"]).name,
    }


def run_pair(executable, rom, directory, driver, timing, args, result):
    with tempfile.TemporaryDirectory(prefix="fceux-presentation-") as temporary:
        home = Path(temporary)
        config = home / "config"
        config.mkdir()
        (config / "fceux.cfg").write_text(case_configuration(driver, timing, result), encoding="utf-8")
        env = test_environment(gui=True)
        for key, subdir in (("XDG_CONFIG_HOME", "xdg"), ("APPDATA", "appdata"),
                            ("LOCALAPPDATA", "localappdata"), ("HOME", "home")):
            env[key] = str(home / subdir)
            Path(env[key]).mkdir()
        process = subprocess.Popen(
            [str(executable), "--config-dir", str(config), "--test-server-port", "0"],
            cwd=executable.parent, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, encoding="utf-8", errors="replace", bufsize=1, env=env,
        )
        result["pid"] = process.pid
        lines = queue.Queue()
        output_thread = threading.Thread(target=collect_output, args=(process.stdout, lines), daemon=True)
        output_thread.start()
        client = None
        try:
            server = read_server_ready(process, lines, 30)
            client = Client(server["port"], server["token"])
            client.socket.settimeout(15)
            client.call("rom.load", {"path": str(rom)})
            client.call("emu.setExecution", {"mode": "realtime", "paused": False})
            observe(client, args.run_seconds - args.running_capture_seconds, driver, timing,
                    False, [], verify_pacing=False)
            result["running"] = capture_phase(
                client, directory / "running.fcprof", args.running_capture_seconds, driver, timing, False, result,
            )
            client.call("emu.setExecution", {"mode": "realtime", "paused": True})
            observe(client, args.settle_seconds, driver, timing, True, [], settings=result)
            result["paused"] = capture_phase(
                client, directory / "paused.fcprof", args.paused_capture_seconds, driver, timing, True, result,
            )
        finally:
            result["normalShutdown"] = stop_fceux(process, client)
            result["exitCode"] = process.returncode
            output_thread.join(timeout=5)
            remaining = []
            while not lines.empty():
                line = lines.get_nowait()
                if "FCEUX_TEST_SERVER_READY " not in line:
                    remaining.append(line)
            (directory / "application.log").write_text("\n".join(remaining) + "\n", encoding="utf-8")
        if not result["normalShutdown"] or result["exitCode"] != 0:
            raise TestFailure(f"Application shutdown failed: {result['exitCode']}, normal={result['normalShutdown']}")


def summary_markdown(report):
    cases = report["cases"]
    counts = {verdict: sum(case["verdict"] == verdict for case in cases) for verdict in ("PASS", "FAIL", "SKIP")}
    lines = [
        f"### Frame presentation baseline: {report['verdict']}",
        "",
        f"**Build configuration: {markdown_cell(report['build']['configuration'])}.** "
        "Compare regressions only with the same build configuration.",
        f"Executable SHA-256: `{report['executableSha256']}`",
        "",
        f"{counts['PASS']} correctness passes, {counts['FAIL']} failures, {counts['SKIP']} skips.",
        "**Performance limits are provisional and not gated.**",
        "Drops exclude unresolved capture edges; repeats are a percentage of presentation submissions.",
        "Paused drops discard repeated game images, not unique gameplay frames. p95 means 95% of samples are at or below that value.",
        "QPainter is the compatibility-first default. Its outcomes count paint events only; displayed drops/repeats "
        "are unknown. Its tests check continued painting and responsiveness, not refresh synchronization. "
        "Do not rank its paint outcomes against other drivers' presentation submissions. Renderer VSync is N/A; "
        "the redundant VSync-on cases are skipped. No driver measures physical scanout.",
        "",
        "| Driver | Timing | Renderer VSync | Integer FPS | Result | Phase | Outcome level | Publish / Transfer / Outcome Hz | Dropped / Eligible (%) | Repeat % | Handoff p95 ms | GUI signal p95 ms | Queue max | Outcome gap max ms | Notes |",
        "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|",
    ]
    if report.get("error"):
        lines[4:4] = ["", "Suite error: " + markdown_cell(report["error"])]
    for case in cases:
        paint_only = case["driver"] == "QPainter"
        vsync = "N/A" if paint_only else ("On" if case["videoVsync"] else "Off")
        prefix = (f"| {case['driver']} | {case['timing']} | "
                  f"{vsync} | {'On' if case['integerFrameRate'] else 'Off'} | "
                  f"{case['verdict']} |")
        for phase in ("running", "paused"):
            data = case.get(phase)
            if data:
                frames = data["frames"]
                rates = frames["ratesHz"]
                rate = " / ".join(f"{rates[kind]:.1f}" for kind in ("publish", "transfer", "present"))
                notes = "; ".join([case.get("error", ""), *frames["warnings"]]).strip("; ")
                if paint_only:
                    notes = "; ".join(filter(None, ["Paint only; displayed outcomes unknown", notes]))
                drop_percent = frames["dropPercentage"]
                drops = (f"{frames['droppedPublications']} / {frames['dropEligiblePublications']} "
                         f"({drop_percent:.2f}%)" if drop_percent is not None else "N/A (no eligible publications)")
                lines.append(
                    f"{prefix} {phase} | {'Paint' if paint_only else 'Submission'} | {rate} | {drops} | {frames['repeatPercentage']:.2f} | "
                    f"{frames['handoffMs']['p95']:.3f} | {frames['guiSignalLatencyMs']['p95']:.3f} | "
                    f"{frames['guiNotificationBacklog']['max']} | {frames['maxPresentationGapIncludingBoundariesMs']:.3f} | "
                    f"{markdown_cell(notes)} |"
                )
        if "running" not in case and "paused" not in case:
            lines.append(f"{prefix} - | - | - | - | - | - | - | - | - | "
                         f"{markdown_cell(case.get('error', case.get('reason', '')))} |")
    return "\n".join(lines) + "\n"


def positive_seconds(value):
    number = float(value)
    if not 0 < number <= 120 or not number < float("inf"):
        raise argparse.ArgumentTypeError("duration must be finite and in (0, 120]")
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fceux", type=Path, help="application; its reported configuration must match --build-config")
    parser.add_argument("--build-config", choices=BUILD_CONFIGS, default="Release",
                        help="required application configuration (default: Release; never falls back to Debug)")
    parser.add_argument("--config-dir", type=Path, help="read recent-ROM history from this normal config folder")
    parser.add_argument("--output", type=Path, help="results root; runs are stored beneath CONFIGURATION/TIMESTAMP")
    parser.add_argument("--run-seconds", type=positive_seconds, default=10)
    parser.add_argument("--running-capture-seconds", type=positive_seconds, default=3)
    parser.add_argument("--settle-seconds", type=positive_seconds, default=1)
    parser.add_argument("--paused-capture-seconds", type=positive_seconds, default=5)
    parser.add_argument("--drivers", type=int, nargs="+", choices=sorted(DRIVERS), default=sorted(DRIVERS),
                        help="video driver ids to run (default: all)")
    parser.add_argument("--rhi-backend", type=int, choices=sorted(RHI_BACKENDS), default=0,
                        help="graphics API for the QRhi driver (default: 0, Auto)")
    parser.add_argument("--vsync-integer-only", action="store_true",
                        help="test only Video VSync timing with integer frame rate enabled")
    args = parser.parse_args()
    if args.run_seconds <= args.running_capture_seconds:
        parser.error("--run-seconds must exceed --running-capture-seconds")
    executable, info = select_application(args.build_config, args.fceux, args.config_dir)
    build = verify_build(info, args.build_config)
    output = result_directory(
        (args.output or ROOT / "build" / "presentation").resolve(),
        build["configuration"], datetime.now().strftime("%Y%m%d-%H%M%S-%f"),
    )
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise TestFailure(f"Output directory must be empty: {output}")
    report = {
        "version": 4, "verdict": "FAIL", "performanceGated": False,
        "build": build,
        "overlays": {"fps": True, "frameOutcomes": True},
        "startedUtc": datetime.now(timezone.utc).isoformat(), "platform": platform.platform(),
        "executable": str(executable), "executableSha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "parameters": {key: value for key, value in vars(args).items() if isinstance(value, (int, float))},
        "cases": [],
    }

    def save():
        (output / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        (output / "summary.md").write_text(summary_markdown(report), encoding="utf-8")

    try:
        report["discovery"] = info
        rom = most_recent_rom(info["configDirectory"])
        report["rom"] = {"path": str(rom), "sha256": hashlib.sha256(rom.read_bytes()).hexdigest()}
        print(f"BUILD: {build['configuration']}\nAPPLICATION: {executable}\nROM: {rom}\nOUTPUT: {output}", flush=True)
        # Enumerate unavailable entries too, so no combination silently disappears.
        timings = (0, 3, 2, 1) if platform.system() == "Linux" else (0, 3, 2)
        for case in matrix_cases(timings, args.drivers, args.rhi_backend,
                                 vsync_integer_only=args.vsync_integer_only):
            driver, timing = case["driverId"], case["timingId"]
            name = f"{case['driver']}{case['rhiBackend']}" if "rhiBackend" in case else case["driver"]
            label = (f"{name}-{case['timing']}-VSync{int(case['videoVsync'])}"
                     f"-Integer{int(case['integerFrameRate'])}")
            report["cases"].append(case)
            reason = supported_pair(info, driver, timing, case["videoVsync"])
            if reason:
                case.update(verdict="SKIP", reason=reason)
            else:
                directory = output / label
                directory.mkdir()
                case["directory"] = directory.name
                started = time.monotonic()
                print(f"RUN: {label}", flush=True)
                try:
                    run_pair(executable, rom, directory, driver, timing, args, case)
                    case["verdict"] = "PASS"
                except (OSError, ValueError, TestFailure, subprocess.SubprocessError) as error:
                    case["error"] = str(error)
                case["seconds"] = time.monotonic() - started
            print(f"{case['verdict']}: {label} "
                  f"{case.get('error', case.get('reason', 'correctness; performance not gated'))}", flush=True)
            save()
        report["verdict"] = "FAIL" if any(case["verdict"] == "FAIL" for case in report["cases"]) else "PASS"
    except (OSError, ValueError, TestFailure, subprocess.SubprocessError) as error:
        report["error"] = str(error)
        raise
    finally:
        save()
        append_step_summary(summary_markdown(report))
    print(summary_markdown(report), flush=True)
    return 0 if report["verdict"] == "PASS" else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, TestFailure, subprocess.SubprocessError, socket.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
