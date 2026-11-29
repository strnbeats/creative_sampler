#!/usr/bin/env python3
"""Local-only listening comparison for selected C.9 boundary experiments."""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import tempfile
import threading
import wave
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlsplit


REPO_ROOT = Path(__file__).resolve().parents[2]
CORPUS_ROOT = REPO_ROOT / "tests/fixtures/auto_slicing/results/corpus-curation"
PCM_ROOT = (CORPUS_ROOT / "c7-expansion/pcm-primary").resolve()
RUNNER_ROOT = (CORPUS_ROOT / "c7-expansion/runner-primary").resolve()
EXPERIMENTS_FILE = (CORPUS_ROOT / "c9-boundary-experiments/experiments.json").resolve()
DECISIONS_FILE = (CORPUS_ROOT / "c10-listening-decisions.csv").resolve()
UI_FILE = Path(__file__).with_name("c10_listening_player.html")
SAMPLE_IDS = ("mel-12", "voc-13", "mel-06")
CHOICES = (
    "A better",
    "B better",
    "Both acceptable",
    "Both unsatisfactory",
    "Difference unclear",
)
DECISION_FIELDS = (
    "comparison_id", "sample_id", "plan_a", "plan_b", "choice", "comments",
    "provisional_reference_ranges_json", "updated_at_utc"
)
MAX_BODY_BYTES = 8192
MAX_COMMENTS = 2000


class C10Error(ValueError):
    pass


def _inside(path: Path, root: Path) -> bool:
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


def content_fingerprint(path: Path) -> str:
    """Match the Offline Runner's dual64-mix-v1 fingerprint exactly."""
    first = 14695981039346656037
    second = 1099511628211 ^ 0x9E3779B97F4A7C15
    mask = (1 << 64) - 1
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(65536), b""):
            for byte in chunk:
                first = ((first ^ byte) * 1099511628211) & mask
                second = ((second ^ (byte + 0x9D)) * 14029467366897019727) & mask
                second ^= second >> 29
    return f"dual64:{first:016x}{second:016x}"


def _slice_rows(boundaries: list[int], sample_rate: int) -> list[dict[str, Any]]:
    return [
        {
            "number": index + 1,
            "startFrame": start,
            "endFrame": end,
            "durationSeconds": round((end - start) / sample_rate, 6),
        }
        for index, (start, end) in enumerate(zip(boundaries, boundaries[1:]))
    ]


def _threshold(minimum_significance: float, sensitivity: float) -> float:
    return minimum_significance + (1.0 - sensitivity) * (1.0 - minimum_significance) * 0.30


def _read_baseline(plan: dict[str, Any], total_frames: int, sample_rate: int) -> dict[str, Any]:
    if not plan.get("valid") or not plan.get("coverageComplete"):
        raise C10Error("Saved baseline plan is invalid or incomplete.")
    boundaries = [item.get("frame") for item in plan.get("boundaries", [])]
    if not boundaries or boundaries[0] != 0 or boundaries[-1] != total_frames:
        raise C10Error("Saved baseline boundaries do not cover the PCM source.")
    if any(not isinstance(value, int) for value in boundaries):
        raise C10Error("Saved baseline contains a non-integer frame boundary.")
    if any(left >= right for left, right in zip(boundaries, boundaries[1:])):
        raise C10Error("Saved baseline boundaries are not strictly increasing.")
    config = plan.get("config", {})
    sensitivity = float(config["sensitivity"])
    minimum_significance = float(config["minimumSignificance"])
    return {
        "name": "baseline",
        "label": "Baseline · Transient",
        "sensitivity": sensitivity,
        "threshold": round(_threshold(minimum_significance, sensitivity), 8),
        "cutPenalty": 0.015,
        "sliceCount": len(boundaries) - 1,
        "boundaries": boundaries,
        "slices": _slice_rows(boundaries, sample_rate),
        "fallback": plan.get("fallback", "none"),
        "eventCounts": {
            "reported": plan.get("reportedEvents", 0),
            "eligible": plan.get("eligibleEvents", 0),
            "retained": plan.get("retainedCandidates", 0),
            "selectedCuts": len(boundaries) - 2,
        },
        "params": {
            "minimumSliceSeconds": config.get("minimumSliceSeconds"),
            "minimumBoundaryDistanceFrames": config.get("minimumBoundaryDistanceFrames"),
            "maximumSlices": config.get("maximumSlices"),
        },
        "delta": {"added": [], "removed": [], "unchanged": boundaries[1:-1]},
    }


def _experiment_plan(
    experiment: dict[str, Any], baseline: dict[str, Any], sample_rate: int, minimum_significance: float
) -> dict[str, Any]:
    boundaries = experiment.get("boundaries")
    if not isinstance(boundaries, list) or any(not isinstance(frame, int) for frame in boundaries):
        raise C10Error("Saved experiment has invalid frame boundaries.")
    if boundaries[0] != 0 or boundaries[-1] != baseline["boundaries"][-1]:
        raise C10Error("Saved experiment does not cover its PCM source.")
    if any(left >= right for left, right in zip(boundaries, boundaries[1:])):
        raise C10Error("Saved experiment boundaries are not strictly increasing.")
    name = str(experiment.get("name", ""))
    if name.startswith("sensitivity_"):
        label = f"Sensitivity · {float(experiment['sensitivity']):.2f}"
    elif name == "penalty_none":
        label = "Cut penalty · 0"
    elif name == "penalty_half":
        label = "Cut penalty · 0.0075"
    else:
        label = name
    return {
        "name": name,
        "label": label,
        "sensitivity": float(experiment["sensitivity"]),
        "threshold": round(_threshold(minimum_significance, float(experiment["sensitivity"])), 8),
        "cutPenalty": float(experiment["cutPenalty"]),
        "sliceCount": len(boundaries) - 1,
        "boundaries": boundaries,
        "slices": _slice_rows(boundaries, sample_rate),
        "fallback": experiment.get("fallback", "none"),
        "eventCounts": experiment.get("eventCounts", {}),
        "params": {
            "minimumSpacingFrames": experiment.get("minimumSpacingFrames"),
            "windowWidthFrames": experiment.get("windowWidthFrames"),
        },
        "delta": experiment.get("boundaryDelta", {"added": [], "removed": [], "unchanged": []}),
    }


def load_dataset(
    experiments_file: Path = EXPERIMENTS_FILE,
    pcm_root: Path = PCM_ROOT,
    runner_root: Path = RUNNER_ROOT,
) -> dict[str, dict[str, Any]]:
    """Build only the three approved cases; never accept a path from the client."""
    pcm_root = pcm_root.resolve(strict=True)
    runner_root = runner_root.resolve(strict=True)
    data = json.loads(experiments_file.read_text(encoding="utf-8"))
    source_rows = {row.get("localId"): row for row in data.get("samples", [])}
    dataset: dict[str, dict[str, Any]] = {}
    for sample_id in SAMPLE_IDS:
        source = source_rows.get(sample_id)
        if source is None:
            raise C10Error(f"C.9 experiment result is missing for {sample_id}.")
        pcm = (pcm_root / f"{sample_id}.wav").resolve(strict=True)
        runner_json = (runner_root / sample_id / "result.json").resolve(strict=True)
        if not _inside(pcm, pcm_root) or not _inside(runner_json, runner_root):
            raise C10Error("A selected local file resolves outside the approved results folders.")
        metadata = json.loads(runner_json.read_text(encoding="utf-8")).get("sample", {})
        with wave.open(str(pcm), "rb") as wav:
            geometry = {
                "sampleRateHz": wav.getframerate(),
                "channels": wav.getnchannels(),
                "frames": wav.getnframes(),
                "bitsPerSample": wav.getsampwidth() * 8,
            }
        expected_geometry = {
            "sampleRateHz": int(metadata.get("sampleRateHz", 0)),
            "channels": int(metadata.get("channels", 0)),
            "frames": int(metadata.get("frames", 0)),
        }
        if any(geometry[field] != expected_geometry[field] for field in expected_geometry):
            raise C10Error(f"PCM geometry mismatch for {sample_id}.")
        expected_path = (pcm_root / f"{sample_id}.wav").resolve()
        recorded_path = Path(str(metadata.get("path", ""))).resolve()
        if recorded_path != expected_path:
            raise C10Error(f"Runner source path does not identify the expected PCM for {sample_id}.")
        fingerprint = content_fingerprint(pcm)
        if fingerprint != metadata.get("contentHash") or fingerprint != source["sample"].get("contentHash"):
            raise C10Error(f"PCM content fingerprint mismatch for {sample_id}.")

        baseline = _read_baseline(source["baseline"]["transient"], geometry["frames"], geometry["sampleRateHz"])
        plans = {"baseline": baseline}
        equivalent_aliases: dict[str, str] = {}
        boundary_representative = {tuple(baseline["boundaries"]): "baseline"}
        for experiment in source.get("experiments", []):
            plan = _experiment_plan(
                experiment, baseline, geometry["sampleRateHz"],
                float(source["baseline"]["transient"]["config"]["minimumSignificance"]),
            )
            if plan["name"] in plans or plan["name"] in equivalent_aliases:
                raise C10Error(f"Duplicate saved plan name for {sample_id}.")
            signature = tuple(plan["boundaries"])
            if signature in boundary_representative:
                equivalent_aliases[plan["name"]] = boundary_representative[signature]
            else:
                plans[plan["name"]] = plan
                boundary_representative[signature] = plan["name"]

        review = source.get("review", {})
        dataset[sample_id] = {
            "id": sample_id,
            "categoryProposal": review.get("categoryProposal", "unconfirmed"),
            "categoryStatus": "preliminary; not human-confirmed",
            "durationSeconds": geometry["frames"] / geometry["sampleRateHz"],
            **geometry,
            "contentHash": fingerprint,
            "sampleRevision": metadata.get("revision"),
            "analysisGeneration": metadata.get("generation"),
            "plans": plans,
            "equivalentPlanAliases": equivalent_aliases,
            "audioPath": pcm,
        }
    return dataset


def _comparison_id(sample_id: str, plan_a: str, plan_b: str) -> str:
    return f"{sample_id}|{plan_a}|{plan_b}"


class DecisionStore:
    """Atomic local CSV store dedicated to C.10 comparison preferences."""

    def __init__(self, path: Path = DECISIONS_FILE):
        self.path = path.resolve()
        self.lock = threading.Lock()

    def _read(self) -> list[dict[str, str]]:
        if not self.path.exists():
            return []
        with self.path.open(newline="", encoding="utf-8-sig") as stream:
            reader = csv.DictReader(stream)
            if reader.fieldnames != list(DECISION_FIELDS):
                raise C10Error("Existing C.10 decisions CSV has an unexpected header; refusing to rewrite it.")
            rows = list(reader)
        by_key: dict[str, dict[str, str]] = {}
        for row in rows:
            if row.get("comparison_id") in by_key:
                raise C10Error("Duplicate comparison IDs exist in the C.10 decisions CSV.")
            by_key[row.get("comparison_id", "")] = row
        return list(by_key.values())

    def list(self) -> list[dict[str, str]]:
        with self.lock:
            return self._read()

    def save(self, payload: dict[str, Any], dataset: dict[str, dict[str, Any]]) -> dict[str, str]:
        sample_id = payload.get("sampleId")
        plan_a = payload.get("planA")
        plan_b = payload.get("planB")
        choice = payload.get("choice")
        comments = payload.get("comments", "")
        if not isinstance(sample_id, str) or sample_id not in dataset:
            raise C10Error("Unknown sample ID.")
        if not isinstance(plan_a, str) or not isinstance(plan_b, str) or plan_a == plan_b:
            raise C10Error("Choose two different plans for comparison.")
        plans = dataset[sample_id]["plans"]
        if plan_a not in plans or plan_b not in plans:
            raise C10Error("Unknown plan for this sample.")
        if choice not in CHOICES:
            raise C10Error("Choose one of the available listening decisions.")
        if not isinstance(comments, str) or len(comments) > MAX_COMMENTS:
            raise C10Error(f"Comments must be at most {MAX_COMMENTS} characters.")
        provisional_ranges = _provisional_ranges(
            payload.get("approxBoundaryTimesSeconds", []), dataset[sample_id]
        )
        row = {
            "comparison_id": _comparison_id(sample_id, plan_a, plan_b),
            "sample_id": sample_id,
            "plan_a": plan_a,
            "plan_b": plan_b,
            "choice": choice,
            "comments": comments,
            "provisional_reference_ranges_json": json.dumps(provisional_ranges, ensure_ascii=False),
            "updated_at_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        }
        with self.lock:
            rows = self._read()
            updated = False
            for index, existing in enumerate(rows):
                if existing["comparison_id"] == row["comparison_id"]:
                    rows[index] = row
                    updated = True
                    break
            if not updated:
                rows.append(row)
            self.path.parent.mkdir(parents=True, exist_ok=True)
            temporary_name = None
            try:
                with tempfile.NamedTemporaryFile(
                    mode="w", newline="", encoding="utf-8", dir=self.path.parent,
                    prefix=self.path.name + ".", suffix=".tmp", delete=False,
                ) as stream:
                    temporary_name = stream.name
                    writer = csv.DictWriter(stream, fieldnames=DECISION_FIELDS)
                    writer.writeheader()
                    writer.writerows(rows)
                    stream.flush()
                    os.fsync(stream.fileno())
                os.replace(temporary_name, self.path)
            except Exception:
                if temporary_name:
                    try:
                        os.unlink(temporary_name)
                    except FileNotFoundError:
                        pass
                raise
        return row


def _provisional_ranges(times: Any, case: dict[str, Any]) -> list[dict[str, Any]]:
    if not isinstance(times, list) or len(times) > 64:
        raise C10Error("Approximate cut times must be a list with at most 64 entries.")
    frames: list[int] = []
    for value in times:
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
            raise C10Error("Approximate cut times must be finite numbers in seconds.")
        if value <= 0 or value >= case["durationSeconds"]:
            raise C10Error("Approximate cut times must lie inside the sample.")
        frames.append(round(value * case["sampleRateHz"]))
    frames.sort()
    tolerance = math.ceil(case["sampleRateHz"] * 0.05)
    ranges: list[dict[str, Any]] = []
    previous_max = -1
    for frame in frames:
        low = max(0, frame - tolerance)
        high = min(case["frames"] - 1, frame + tolerance)
        if low <= previous_max:
            raise C10Error("Approximate cut times are too close to define separate ranges.")
        ranges.append({
            "minFrame": low,
            "maxFrame": high,
            "preferredFrame": frame,
            "confirmationStatus": "provisional",
            "provenance": {
                "kind": "user",
                "comment": "Approximate user-entered time converted to a ±50 ms PCM frame range; unconfirmed.",
            },
        })
        previous_max = high
    return ranges


def make_handler(dataset: dict[str, dict[str, Any]], decisions: DecisionStore, ui_file: Path):
    class Handler(BaseHTTPRequestHandler):
        server_version = "C10Listening/1.0"

        def _send(self, status: int, body: bytes, content_type: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header(
                "Content-Security-Policy",
                "default-src 'self'; connect-src 'self'; media-src blob:; img-src 'self' data:; "
                "style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'; "
                "object-src 'none'; frame-ancestors 'none'; base-uri 'none'",
            )
            self.end_headers()
            self.wfile.write(body)

        def _json(self, status: int, value: Any) -> None:
            self._send(status, json.dumps(value, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")

        def do_GET(self) -> None:
            parsed = urlsplit(self.path)
            if parsed.path == "/":
                self._send(200, ui_file.read_bytes(), "text/html; charset=utf-8")
                return
            if parsed.path == "/api/samples":
                self._json(200, [{key: value for key, value in case.items() if key not in ("plans", "audioPath")}
                                 | {"planNames": list(case["plans"])} for case in dataset.values()])
                return
            if parsed.path == "/api/case":
                sample_id = parse_qs(parsed.query).get("id", [""])[0]
                case = dataset.get(sample_id)
                if case is None:
                    self._json(404, {"error": "Unknown sample ID."})
                    return
                self._json(200, {key: value for key, value in case.items() if key != "audioPath"})
                return
            if parsed.path == "/api/audio":
                sample_id = parse_qs(parsed.query).get("id", [""])[0]
                case = dataset.get(sample_id)
                if case is None:
                    self._json(404, {"error": "Unknown sample ID."})
                    return
                audio_path = case["audioPath"]
                if audio_path.stat().st_size > 50 * 1024 * 1024:
                    self._json(413, {"error": "PCM file exceeds the local player size limit."})
                    return
                self._send(200, audio_path.read_bytes(), "audio/wav")
                return
            if parsed.path == "/api/decisions":
                try:
                    self._json(200, decisions.list())
                except C10Error as error:
                    self._json(409, {"error": str(error)})
                return
            self._json(404, {"error": "Not found."})

        def do_POST(self) -> None:
            if urlsplit(self.path).path != "/api/decision":
                self._json(404, {"error": "Not found."})
                return
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > MAX_BODY_BYTES:
                    raise C10Error("Request body is empty or too large.")
                payload = json.loads(self.rfile.read(length))
                row = decisions.save(payload, dataset)
                self._json(200, {"saved": True, "decision": row})
            except (C10Error, json.JSONDecodeError, ValueError, UnicodeError) as error:
                self._json(400, {"error": str(error)})

        def log_message(self, format: str, *args: Any) -> None:
            print(f"[C10] {self.address_string()} - {format % args}")

    return Handler


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8766)
    args = parser.parse_args()
    dataset = load_dataset()
    decisions = DecisionStore()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(dataset, decisions, UI_FILE))
    print(f"C.10 Listening Player: http://127.0.0.1:{server.server_port}/")
    print(f"Comparisons will be saved to: {decisions.path}")
    print("Press Ctrl-C to stop the local server.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
