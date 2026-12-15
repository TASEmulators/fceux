import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from presentation_capture import CHUNK, HEADER, MARKER, analyze_frames, analyze_profiler, distribution
from run_presentation import (
    case_configuration, check_status, matrix_cases, most_recent_rom,
    positive_seconds, result_directory, select_application, summary_markdown, supported_pair, verify_build,
)
from run_scenario import TestFailure


def profiler_fixture():
    data = bytearray(HEADER.pack(b"FCEUPROF", 1, 1000, 100))

    def chunk(kind, payload):
        data.extend(CHUNK.pack(kind, len(payload)) + payload)

    for key, text in enumerate(("file.cpp", "function", "work")):
        chunk(1, struct.pack("<I", key) + text.encode())
    chunk(2, struct.pack("<5I", 0, 1, 0, 1, 2))
    for tid, name in ((1, b"GUI"), (2, b"Emulator")):
        chunk(3, struct.pack("<I", tid) + name)
        chunk(4, struct.pack("<II", tid, 2) + MARKER.pack(0, 0, 100) + MARKER.pack(1, 0, 110))
    chunk(5, struct.pack("<Q", 4))
    return bytes(data)


def frame_fixture(period=0.02, count=20):
    events = []
    for frame in range(count):
        timestamp = period * frame
        events.extend([["publish", frame, timestamp], ["signal-send", frame, timestamp + 0.0001],
                       ["signal-receive", frame, timestamp + 0.0005], ["transfer", frame, timestamp + 0.001],
                       ["present", frame, timestamp + 0.002]])
    return {"version": 1, "overflow": False, "durationSeconds": period * count, "events": events}


class PresentationTests(unittest.TestCase):
    def analyze_trace(self, trace):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "trace.json"
            path.write_text(json.dumps(trace), encoding="utf-8")
            return analyze_frames(path, 1 / 60)

    def test_percentiles_are_nearest_rank_and_empty_is_explicit(self):
        result = distribution(list(range(1, 101)))
        self.assertEqual((result["median"], result["p95"], result["p99"]), (50, 95, 99))
        self.assertIsNone(distribution([])["p95"])

    def test_valid_profiler_and_inclusive_scope_times(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "capture.fcprof"
            path.write_bytes(profiler_fixture())
            result = analyze_profiler(path)
        self.assertEqual(result["markers"], 4)
        self.assertEqual(len(result["threads"]), 2)
        self.assertEqual(result["scopes"][0]["inclusiveMs"]["median"], 10)

    def test_profiler_rejects_truncation_count_mismatch_and_trailing_data(self):
        fixture = profiler_fixture()
        broken = (
            fixture[:12], fixture[:-1], fixture[:-13],
            fixture[:-8] + struct.pack("<Q", 5),
            fixture + CHUNK.pack(1, 4) + b"oops",
            HEADER.pack(b"FCEUPROF", 99, 1000, 100) + fixture[HEADER.size:],
            HEADER.pack(b"FCEUPROF", 1, 0, 100) + fixture[HEADER.size:],
        )
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "capture.fcprof"
            for data in broken:
                with self.subTest(data=data[:30]):
                    path.write_bytes(data)
                    with self.assertRaises(TestFailure):
                        analyze_profiler(path)

    def test_frame_ids_correlate_handoffs_without_pixel_changes(self):
        result = self.analyze_trace(frame_fixture())
        self.assertEqual(result["counts"], {"publish": 20, "transfer": 20, "present": 20})
        self.assertAlmostEqual(result["handoffMs"]["p95"], 1)
        self.assertAlmostEqual(result["publicationToFirstPresentMs"]["median"], 2)
        self.assertEqual(result["warnings"], [])
        self.assertEqual(result["dropPercentage"], 0)

    def test_display_repeats_and_coalesced_publications_are_not_failures(self):
        trace = frame_fixture()
        trace["events"] = [event for event in trace["events"] if not (event[0] in ("transfer", "present") and event[1] == 3)]
        trace["events"].insert(5, ["present", 0, 0.01])
        result = self.analyze_trace(trace)
        self.assertEqual(result["repeatedSubmissions"], 1)
        self.assertEqual(result["publicationsNotPresentedInCapture"], 1)
        self.assertEqual(result["droppedPublications"], 1)
        self.assertEqual(result["dropEligiblePublications"], 20)
        self.assertEqual(result["dropPercentage"], 5)
        self.assertEqual(result["repeatPercentage"], 5)
        self.assertEqual(result["warnings"], [])

    def test_drop_percentage_excludes_unresolved_capture_edges(self):
        trace = frame_fixture()
        trace["events"] = [event for event in trace["events"]
                           if not (event[0] == "present" and event[1] in (0, 3, 19))]
        result = self.analyze_trace(trace)
        self.assertEqual(result["publicationsNotPresentedInCapture"], 3)
        self.assertEqual(result["dropBoundaryExcludedPublications"], 2)
        self.assertEqual(result["dropEligiblePublications"], 18)
        self.assertEqual(result["droppedPublications"], 1)
        self.assertAlmostEqual(result["dropPercentage"], 100 / 18)

    def test_drop_percentage_handles_publication_id_wrap(self):
        trace = frame_fixture()
        for event in trace["events"]:
            if event[0] in ("publish", "transfer", "present"):
                event[1] = (event[1] + 0xFFFFFFF8) % (1 << 32)
        result = self.analyze_trace(trace)
        self.assertEqual(result["dropPercentage"], 0)
        self.assertEqual(result["dropEligiblePublications"], 20)

    def test_full_matrix_covers_settings_independently(self):
        cases = list(matrix_cases((0, 3, 2)))
        self.assertEqual(len(cases), 60)
        self.assertEqual(len({(case["driverId"], case["timingId"], case["videoVsync"],
                               case["integerFrameRate"]) for case in cases}), 60)
        for case in cases:
            config = case_configuration(case["driverId"], case["timingId"], case)
            self.assertIn(f"SDL.VideoVsync = {int(case['videoVsync'])}\n", config)
            self.assertIn(f"SDL.IntFrameRate = {int(case['integerFrameRate'])}\n", config)
            self.assertIn("SDL.TextOverlay.ShowFPS = 1\n", config)
            self.assertIn("SDL.TextOverlay.ShowFrameOutcomes = 1\n", config)

    def test_vsync_integer_only_preserves_renderer_vsync_support_rules(self):
        info = {"drivers": [0, 1, 2, 3, 4], "timings": [0, 3, 2, 1], "windowsVsync": False}
        cases = list(matrix_cases(info["timings"], vsync_integer_only=True))
        self.assertEqual(len(cases), 10)
        self.assertTrue(all(case["timing"] == "VideoVSync" and case["integerFrameRate"] for case in cases))
        for windows_vsync, expected in ((False, {(0, True), (3, True), (4, True)}),
                                        (True, {(0, False), (0, True), (1, False), (1, True),
                                                (2, False), (3, False), (3, True), (4, False), (4, True)})):
            with self.subTest(windows_vsync=windows_vsync):
                info["windowsVsync"] = windows_vsync
                runnable = {(case["driverId"], case["videoVsync"]) for case in cases
                            if supported_pair(info, case["driverId"], case["timingId"], case["videoVsync"]) is None}
                self.assertEqual(runnable, expected)

    def test_notification_latency_and_queue_growth_are_measured_separately(self):
        trace = frame_fixture(count=100)
        trace["durationSeconds"] = 2.2
        for event in trace["events"]:
            if event[0] == "signal-receive":
                event[2] += event[1] * 0.001
        trace["events"].sort(key=lambda event: event[2])
        result = self.analyze_trace(trace)
        self.assertGreater(result["guiSignalLatencyMs"]["p95"], 90)
        self.assertGreater(result["guiNotificationBacklog"]["max"], 2)
        self.assertGreater(result["meanNotificationBacklogGrowthFirstToLastQuarter"], 2)
        self.assertTrue(any("notification backlog" in warning for warning in result["warnings"]))
        self.assertAlmostEqual(result["handoffMs"]["p95"], 1)

    def test_coalesced_notification_ids_are_independent_of_publication_ids(self):
        trace = frame_fixture()
        trace["events"] = [event for event in trace["events"]
                           if not (event[0].startswith("signal-") and event[1] == 3)]
        for event in trace["events"]:
            if event[0].startswith("signal-") and event[1] > 3:
                event[1] -= 1
        result = self.analyze_trace(trace)
        self.assertEqual(result["notificationCounts"]["signal-send"], 19)
        self.assertEqual(result["counts"]["publish"], 20)
        self.assertAlmostEqual(result["guiSignalLatencyMs"]["p95"], 0.4)
        self.assertEqual(result["guiNotificationBacklog"]["max"], 1)

    def test_paused_submission_stream_stopping_mid_capture_is_visible(self):
        trace = frame_fixture()
        trace["durationSeconds"] = 5
        result = self.analyze_trace(trace)
        self.assertGreater(result["maxPresentationGapIncludingBoundariesMs"], 4000)
        self.assertTrue(any("250 ms" in warning for warning in result["warnings"]))

    def test_no_progress_overflow_and_malformed_trace_fail(self):
        for update in ({"events": []}, {"overflow": True}, {"durationSeconds": 0},
                       {"events": [["publish", 0, float("nan")]]},
                       {"events": [["publish", 0, 0.1], ["publish", 1, 0.05]]},
                       {"events": [["publish", 0, 0.0], ["publish", 2, 0.1]]}):
            with self.subTest(update=update):
                trace = frame_fixture()
                trace.update(update)
                with self.assertRaises(TestFailure):
                    self.analyze_trace(trace)

    def test_recent_rom_is_first_entry_not_first_existing_entry(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            rom = root / "test ROM.nes"
            rom.write_bytes(b"fixture")
            config = root / "fceux.cfg"
            config.write_text(f"SDL.RecentRom00 = {rom}\n", encoding="utf-8")
            self.assertEqual(most_recent_rom(root), rom.resolve())
            config.write_text(f"SDL.RecentRom00 = {root / 'missing.nes'}\nSDL.RecentRom01 = {rom}\n", encoding="utf-8")
            with self.assertRaisesRegex(TestFailure, "missing"):
                most_recent_rom(root)

    def test_unavailable_pairs_and_unexpected_fallbacks(self):
        info = {"drivers": [0, 1, 2], "timings": [0, 2, 3], "windowsVsync": False}
        self.assertIsNotNone(supported_pair(info, 3, 0))
        self.assertIsNotNone(supported_pair(info, 1, 2))
        self.assertIsNone(supported_pair(info, 0, 2))
        self.assertIsNotNone(supported_pair(info, 0, 2, False))
        info["windowsVsync"] = True
        self.assertIsNone(supported_pair(info, 1, 2))
        self.assertIsNone(supported_pair(info, 0, 2, False))
        good = {"driver": 0, "timing": 2, "pacing": 2, "realtime": True, "paused": False}
        check_status(good, 0, 2, False)
        for update in ({"driver": 2}, {"timing": 0}, {"pacing": 3}, {"paused": True}, {"realtime": False}):
            with self.subTest(update=update):
                with self.assertRaises(TestFailure):
                    check_status({**good, **update}, 0, 2, False)
        check_status({**good, "paused": True, "pacing": 0}, 0, 2, True)

    def test_requested_settings_and_overlays_are_verified(self):
        settings = {"videoVsync": False, "integerFrameRate": True}
        good = {"driver": 0, "timing": 0, "pacing": 0, "realtime": True, "paused": False,
                **settings, "fpsOverlay": True, "frameOutcomesOverlay": True}
        check_status(good, 0, 0, False, settings)
        for key in ("videoVsync", "integerFrameRate", "fpsOverlay", "frameOutcomesOverlay"):
            with self.subTest(key=key), self.assertRaises(TestFailure):
                check_status({**good, key: not good[key]}, 0, 0, False, settings)

    def test_report_distinguishes_correctness_from_performance_gating(self):
        report = {"verdict": "PASS", "build": {"configuration": "Debug"}, "executableSha256": "abc", "cases": [
            {"driver": "Vulkan", "timing": "Sleep", "videoVsync": False, "integerFrameRate": True,
             "verdict": "SKIP", "reason": "Not built"},
        ]}
        text = summary_markdown(report)
        self.assertIn("Performance limits are provisional and not gated", text)
        self.assertIn("Not built", text)
        self.assertIn("Build configuration: Debug", text)
        self.assertIn("same build configuration", text)

    def test_summary_displays_settings_drop_denominator_and_repeat_percentage(self):
        frames = self.analyze_trace(frame_fixture())
        report = {"verdict": "PASS", "build": {"configuration": "Release"}, "executableSha256": "abc", "cases": [
            {"driver": "SDL", "timing": "Sleep", "videoVsync": False, "integerFrameRate": True,
             "verdict": "PASS", "running": {"frames": frames}},
        ]}
        text = summary_markdown(report)
        self.assertIn("| SDL | Sleep | Off | On | PASS | running |", text)
        self.assertIn("0 / 20 (0.00%)", text)
        rows = [line for line in text.splitlines() if line.startswith("|")]
        self.assertEqual(len({len(row.split("|")) for row in rows}), 1)

    def test_qpainter_is_paint_only_and_vsync_is_not_applicable(self):
        info = {"drivers": [2], "timings": [0, 2], "windowsVsync": True}
        self.assertIsNone(supported_pair(info, 2, 0, False))
        self.assertIsNone(supported_pair(info, 2, 2, False))
        self.assertIn("unsupported", supported_pair(info, 2, 0, True))
        cases = list(matrix_cases((0, 3, 2)))
        qpainter = [case for case in cases if case["driverId"] == 2]
        self.assertTrue(all(case["measurementLevel"] == "paint" and
                            not case["rendererVsyncSupported"] and
                            case["testRole"] == "compatibility-responsiveness" for case in qpainter))
        report = {"verdict": "PASS", "build": {"configuration": "Release"}, "executableSha256": "abc",
                  "cases": [{**qpainter[0], "verdict": "PASS",
                             "running": {"frames": self.analyze_trace(frame_fixture())}},
                            {**qpainter[1], "verdict": "SKIP", "reason": "Unsupported"}]}
        text = summary_markdown(report)
        self.assertIn("| QPainter | Sleep | N/A |", text)
        self.assertIn("| running | Paint |", text)
        self.assertIn("displayed outcomes unknown", text)
        rows = [line for line in text.splitlines() if line.startswith("|")]
        self.assertEqual(len({len(row.split("|")) for row in rows}), 1)

    def test_build_configuration_is_reported_by_binary_not_inferred_from_its_name(self):
        for info in ({}, {"build": {}}, {"build": {"configuration": ""}},
                     {"build": {"configuration": "Debug"}}, {"build": {"configuration": "RelWithDebInfo"}}):
            with self.subTest(info=info), self.assertRaises(TestFailure):
                verify_build(info, "Release")
        self.assertEqual(verify_build({"build": {"configuration": "Release"}}, "Release"),
                         {"configuration": "Release"})

    def test_newer_debug_binary_does_not_replace_release_baseline(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            release, debug = root / "older.exe", root / "newer.exe"
            release.touch()
            debug.touch()
            metadata = {
                release.resolve(): {"build": {"configuration": "Release"}},
                debug.resolve(): {"build": {"configuration": "Debug"}},
            }
            with patch("run_presentation.application_candidates", return_value=[debug, release]), \
                    patch("run_presentation.discover", side_effect=lambda path, _: metadata[path.resolve()]):
                path, info = select_application("Release")
                self.assertEqual(path, release)
                self.assertEqual(info["build"]["configuration"], "Release")
                with self.assertRaisesRegex(TestFailure, "no cross-configuration fallback"):
                    select_application("Release", debug)
                self.assertEqual(select_application("Debug", debug)[0], debug)

    def test_missing_release_does_not_silently_run_debug(self):
        with tempfile.TemporaryDirectory() as temporary:
            debug = Path(temporary) / "fceux.exe"
            debug.touch()
            with patch("run_presentation.application_candidates", return_value=[debug]), \
                    patch("run_presentation.discover", return_value={"build": {"configuration": "Debug"}}):
                with self.assertRaisesRegex(TestFailure, "No usable Release"):
                    select_application("Release")

    def test_result_directories_separate_all_configurations_even_with_custom_root(self):
        root = Path("custom-results")
        paths = {result_directory(root, config, "same-time")
                 for config in ("Release", "Debug", "RelWithDebInfo", "MinSizeRel")}
        self.assertEqual(len(paths), 4)
        self.assertIn(root / "Release" / "same-time", paths)
        self.assertIn(root / "Debug" / "same-time", paths)

    def test_nonfinite_or_zero_durations_are_rejected(self):
        import argparse
        for value in ("nan", "inf", "0", "-1", "121"):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                positive_seconds(value)


if __name__ == "__main__":
    unittest.main()
