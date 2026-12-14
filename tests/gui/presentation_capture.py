"""Strict profiler reader and frame-ID-correlated presentation baseline analysis."""

import json
import math
import struct
from collections import Counter, defaultdict
from pathlib import Path

from run_scenario import TestFailure


HEADER = struct.Struct("<8sIQQ")
CHUNK = struct.Struct("<BI")
MARKER = struct.Struct("<BIQ")


def distribution(values):
    values = sorted(values)
    if not values:
        return {"count": 0, "min": None, "median": None, "p95": None, "p99": None, "max": None}

    def percentile(fraction):
        return values[max(0, math.ceil(len(values) * fraction) - 1)]

    return {
        "count": len(values), "min": values[0], "median": percentile(0.5),
        "p95": percentile(0.95), "p99": percentile(0.99), "max": values[-1],
    }


def analyze_profiler(path):
    strings, sites, threads = {}, {}, {}
    stacks, counts, durations = defaultdict(list), Counter(), defaultdict(list)
    footer = None
    boundary_ends = 0
    first, last = None, None
    last_by_thread = {}

    def invalid(message):
        raise TestFailure(f"{path}: {message}")

    with open(path, "rb") as source:
        header = source.read(HEADER.size)
        if len(header) != HEADER.size:
            invalid("truncated profiler header")
        magic, version, frequency, start = HEADER.unpack(header)
        if magic != b"FCEUPROF" or version != 1 or frequency == 0:
            invalid("unsupported profiler header")
        while True:
            chunk = source.read(CHUNK.size)
            if not chunk:
                break
            if footer is not None:
                invalid("data after profiler footer")
            if len(chunk) != CHUNK.size:
                invalid("truncated chunk header")
            kind, size = CHUNK.unpack(chunk)
            if size > 64 * 1024 * 1024:
                invalid("oversized profiler chunk")
            body = source.read(size)
            if len(body) != size:
                invalid("truncated profiler chunk")
            if kind in (1, 3):
                if size < 4:
                    invalid("invalid string/thread chunk")
                key = struct.unpack_from("<I", body)[0]
                try:
                    text = body[4:].decode("utf-8")
                except UnicodeDecodeError as error:
                    invalid(f"invalid UTF-8: {error}")
                (strings if kind == 1 else threads)[key] = text
            elif kind == 2:
                if size != 20:
                    invalid("invalid site chunk")
                site, line, file_id, func_id, comment_id = struct.unpack("<5I", body)
                if any(key not in strings for key in (file_id, func_id, comment_id)):
                    invalid("site references an undefined string")
                sites[site] = strings[comment_id] or strings[func_id]
            elif kind == 4:
                if size < 8:
                    invalid("invalid marker block")
                tid, count = struct.unpack_from("<II", body)
                if tid not in threads or size != 8 + count * MARKER.size:
                    invalid("invalid marker count or undefined thread")
                for offset in range(8, size, MARKER.size):
                    marker, site, timestamp = MARKER.unpack_from(body, offset)
                    if marker not in (0, 1) or site not in sites:
                        invalid("invalid marker type or undefined site")
                    if timestamp < last_by_thread.get(tid, timestamp):
                        invalid("nonmonotonic thread timestamps")
                    last_by_thread[tid] = timestamp
                    counts[tid] += 1
                    first = timestamp if first is None else min(first, timestamp)
                    last = timestamp if last is None else max(last, timestamp)
                    stack = stacks[tid]
                    if marker == 0:
                        stack.append((site, timestamp))
                    elif not stack:
                        # Capturing may start while an already-profiled scope is ending.
                        boundary_ends += 1
                    else:
                        opened_site, opened_at = stack.pop()
                        if opened_site != site:
                            invalid("mismatched profiler scope")
                        durations[(tid, sites[site])].append((timestamp - opened_at) * 1000 / frequency)
            elif kind == 5:
                if size != 8:
                    invalid("invalid footer")
                footer = struct.unpack("<Q", body)[0]
            else:
                invalid(f"unknown profiler chunk {kind}")
    if footer is None or footer != sum(counts.values()):
        invalid("missing footer or marker count mismatch")
    active_names = {threads[tid] for tid, count in counts.items() if count > 0}
    if not {"GUI", "Emulator"}.issubset(active_names):
        invalid("capture must contain both GUI and Emulator activity")
    return {
        "markers": footer,
        "durationSeconds": (last - first) / frequency if first is not None else 0,
        "threads": {str(tid): {"name": threads[tid], "markers": count} for tid, count in counts.items()},
        "boundaryEndMarkers": boundary_ends,
        "unclosedScopes": sum(len(stack) for stack in stacks.values()),
        "scopes": [
            {"thread": threads[tid], "name": name, "inclusiveMs": distribution(values),
             "totalInclusiveMs": sum(values)}
            for (tid, name), values in sorted(durations.items())
        ],
    }


def analyze_frames(path, expected_period):
    trace = json.loads(Path(path).read_text(encoding="utf-8"))
    if trace.get("version") != 1 or trace.get("overflow") is not False:
        raise TestFailure(f"{path}: unsupported or overflowed presentation trace")
    duration = trace.get("durationSeconds")
    if not isinstance(duration, (int, float)) or not math.isfinite(duration) or duration <= 0:
        raise TestFailure(f"{path}: invalid capture duration")
    if not math.isfinite(expected_period) or expected_period <= 0:
        raise TestFailure("Invalid expected frame period")
    events = trace.get("events")
    if not isinstance(events, list):
        raise TestFailure(f"{path}: missing presentation events")
    publications, transferred, shown, signals = {}, set(), set(), {}
    times = defaultdict(list)
    latencies, present_latencies, lags = [], [], []
    signal_latencies, backlogs = [], []
    last_sent = None
    last_received = None
    latest_transfer = None
    previous_time = -1
    previous_published = None
    previous_shown = None
    repeats = 0
    for event in events:
        if not isinstance(event, list) or len(event) != 3:
            raise TestFailure(f"{path}: malformed presentation event")
        kind, frame, timestamp = event
        if (kind not in ("publish", "transfer", "present", "signal-send", "signal-receive") or type(frame) is not int
                or not 0 <= frame <= 0xFFFFFFFF or not isinstance(timestamp, (int, float))
                or not math.isfinite(timestamp) or not previous_time <= timestamp <= duration):
            raise TestFailure(f"{path}: invalid presentation event")
        previous_time = timestamp
        times[kind].append(timestamp)
        if kind == "signal-send":
            if last_sent is not None and frame != (last_sent + 1) % (1 << 32):
                raise TestFailure(f"{path}: discontinuous notification IDs")
            signals[frame] = timestamp
            last_sent = frame
            if last_received is not None:
                backlogs.append((timestamp, (frame - last_received) % (1 << 32)))
        elif kind == "signal-receive":
            if last_received is not None and frame != (last_received + 1) % (1 << 32):
                raise TestFailure(f"{path}: discontinuous received notification IDs")
            last_received = frame
            if frame in signals:
                signal_latencies.append((timestamp - signals.pop(frame)) * 1000)
            if last_sent is not None:
                backlogs.append((timestamp, (last_sent - frame) % (1 << 32)))
        elif kind == "publish":
            if previous_published is not None and frame != (previous_published + 1) % (1 << 32):
                raise TestFailure(f"{path}: discontinuous publication IDs")
            publications[frame] = timestamp
            previous_published = frame
        elif kind == "transfer":
            if frame in transferred:
                raise TestFailure(f"{path}: duplicate frame transfer")
            transferred.add(frame)
            latest_transfer = frame
            if frame in publications:
                latencies.append((timestamp - publications[frame]) * 1000)
        else:
            if latest_transfer is not None and frame != latest_transfer:
                raise TestFailure(f"{path}: presentation does not match the latest transferred image")
            if previous_shown == frame:
                repeats += 1
            if frame in publications and frame not in shown:
                present_latencies.append((timestamp - publications[frame]) * 1000)
            shown.add(frame)
            previous_shown = frame
            if previous_published is not None:
                lags.append((timestamp, (previous_published - frame) % (1 << 32)))
    for kind in ("publish", "transfer", "present", "signal-send", "signal-receive"):
        if len(times[kind]) < 2:
            raise TestFailure(f"{path}: insufficient {kind} progress ({len(times[kind])} events)")
    if not latencies or not present_latencies or not signal_latencies:
        raise TestFailure(f"{path}: no frame-ID-correlated handoffs/presentations")
    intervals = [(b - a) * 1000 for a, b in zip(times["present"], times["present"][1:])]
    gaps = [times["present"][0] * 1000, *intervals, (duration - times["present"][-1]) * 1000]
    handoff = distribution(latencies)
    warnings = []
    if max(gaps) > 250:
        warnings.append(f"Maximum presentation gap {max(gaps):.3f} ms exceeds provisional 250 ms limit")
    handoff_limit = 2 * expected_period * 1000
    if handoff["p95"] > handoff_limit:
        warnings.append(f"p95 handoff {handoff['p95']:.3f} ms exceeds provisional {handoff_limit:.3f} ms limit")
    signal_latency = distribution(signal_latencies)
    if signal_latency["p95"] > handoff_limit:
        warnings.append(f"p95 GUI signal latency {signal_latency['p95']:.3f} ms exceeds provisional {handoff_limit:.3f} ms limit")
    early = [lag for timestamp, lag in lags if timestamp < duration / 4]
    late = [lag for timestamp, lag in lags if timestamp >= duration * 3 / 4]
    growth = (sum(late) / len(late) - sum(early) / len(early)) if early and late else None
    if growth is not None and growth > 2:
        warnings.append(f"Mean publication-ID lag grew by {growth:.3f}; provisional warning only")
    early_backlog = [lag for timestamp, lag in backlogs if timestamp < duration / 4]
    late_backlog = [lag for timestamp, lag in backlogs if timestamp >= duration * 3 / 4]
    backlog_growth = (sum(late_backlog) / len(late_backlog) - sum(early_backlog) / len(early_backlog)
                      if early_backlog and late_backlog else None)
    if backlog_growth is not None and backlog_growth > 2:
        warnings.append(f"Mean GUI notification backlog grew by {backlog_growth:.3f}; provisional warning only")
    # Only adjudicate publications bracketed by observed presentations. Publications
    # outside this span may have been shown before capture or still be awaiting display.
    ordered_publications = list(publications)
    shown_indices = [index for index, frame in enumerate(ordered_publications) if frame in shown]
    eligible = (set(ordered_publications[min(shown_indices):max(shown_indices) + 1])
                if shown_indices else set())
    dropped = len(eligible - shown)
    return {
        "durationSeconds": duration,
        "counts": {kind: len(times[kind]) for kind in ("publish", "transfer", "present")},
        "ratesHz": {kind: len(times[kind]) / duration for kind in ("publish", "transfer", "present")},
        "repeatedSubmissions": repeats,
        "repeatPercentage": 100 * repeats / len(times["present"]),
        "droppedPublications": dropped,
        "dropEligiblePublications": len(eligible),
        "dropBoundaryExcludedPublications": len(publications) - len(eligible),
        "dropPercentage": 100 * dropped / len(eligible) if eligible else None,
        "publicationsNotPresentedInCapture": len(publications.keys() - shown),
        "publicationsNotTransferredInCapture": len(publications.keys() - transferred),
        "presentationIntervalsMs": distribution(intervals),
        "maxPresentationGapIncludingBoundariesMs": max(gaps),
        "handoffMs": handoff,
        "publicationToFirstPresentMs": distribution(present_latencies),
        "guiSignalLatencyMs": signal_latency,
        "guiNotificationBacklog": distribution([lag for timestamp, lag in backlogs]),
        "meanNotificationBacklogGrowthFirstToLastQuarter": backlog_growth,
        "notificationCounts": {kind: len(times[kind]) for kind in ("signal-send", "signal-receive")},
        "publicationIdLag": distribution([lag for timestamp, lag in lags]),
        "meanLagGrowthFirstToLastQuarter": growth,
        "expectedFramePeriodMs": expected_period * 1000,
        "warnings": warnings,
    }
