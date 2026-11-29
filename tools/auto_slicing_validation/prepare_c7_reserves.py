#!/usr/bin/env python3
"""Decode the saved Apple Loop reserve candidates into a local C.7 corpus."""

from __future__ import annotations

import argparse
import csv
import json
import shutil
import subprocess
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
CORPUS_ROOT = REPO_ROOT / "tests/fixtures/auto_slicing/results/corpus-curation"
SOURCE_CANDIDATES = CORPUS_ROOT / "curated_candidates.csv"
DEFAULT_OUTPUT = CORPUS_ROOT / "c7-expansion"
MANIFEST_FIELDS = [
    "local_id", "relative_path", "category", "sample_rate", "channels", "duration_seconds",
    "reference_bpm", "reference_phase_frame", "important_attack_frames",
    "preferred_boundary_frames", "avoid_cut_intervals_frames", "permission_note",
    "subcategory", "source", "format", "expected_characteristics", "review_status", "notes",
]


def probe_audio(path: Path, ffprobe: str) -> dict[str, object]:
    completed = subprocess.run(
        [
            ffprobe, "-v", "error", "-select_streams", "a:0", "-show_entries",
            "stream=codec_name,sample_rate,channels,bits_per_sample,bits_per_raw_sample",
            "-show_entries", "format=duration", "-of", "json", str(path),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    data = json.loads(completed.stdout)
    streams = data.get("streams") or []
    if len(streams) != 1:
        raise ValueError("expected exactly one decodable audio stream")
    stream = streams[0]
    return {
        "codec": str(stream.get("codec_name", "")),
        "sample_rate": int(stream.get("sample_rate", 0)),
        "channels": int(stream.get("channels", 0)),
        "bits": int(stream.get("bits_per_sample") or stream.get("bits_per_raw_sample") or 0),
        "duration": float(data.get("format", {}).get("duration", 0.0)),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-root", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    output_root = args.output_root.resolve()
    if not output_root.is_relative_to(CORPUS_ROOT.resolve()):
        parser.error("--output-root must remain under the ignored corpus-curation results directory")
    ffmpeg = shutil.which("ffmpeg")
    ffprobe = shutil.which("ffprobe")
    if not ffmpeg or not ffprobe:
        parser.error("FFmpeg and ffprobe must already be installed and available on PATH")
    if not SOURCE_CANDIDATES.is_file():
        parser.error(f"local candidate inventory is missing: {SOURCE_CANDIDATES}")

    with SOURCE_CANDIDATES.open(newline="", encoding="utf-8-sig") as stream:
        all_candidates = list(csv.DictReader(stream))
    reserves = [row for row in all_candidates if row.get("selection_role") == "reserve"]
    if not reserves:
        parser.error("the saved candidate inventory contains no reserve rows")
    pcm_root = output_root / "pcm-primary"
    if output_root.exists() and any(output_root.iterdir()):
        parser.error(f"refusing to overwrite existing local results: {output_root}")
    pcm_root.mkdir(parents=True, exist_ok=True)
    output_root.mkdir(parents=True, exist_ok=True)

    manifest: list[dict[str, str]] = []
    report: list[dict[str, str]] = []
    for row in reserves:
        sample_id = row.get("id", "")
        source = Path(row.get("absolute_source_path", ""))
        destination = pcm_root / f"{sample_id}.wav"
        try:
            if not sample_id or not source.is_file():
                raise FileNotFoundError("saved candidate source path is unavailable")
            source_info = probe_audio(source, ffprobe)
            if source_info["codec"] != "aac":
                raise ValueError(f"expected AAC source, found {source_info['codec'] or 'unknown'}")
            rate = int(row.get("sample_rate_hz", 0))
            channels = int(row.get("channels", 0))
            if rate <= 0 or channels not in (1, 2):
                raise ValueError("inventory has invalid sample rate or channel count")
            subprocess.run(
                [
                    ffmpeg, "-v", "error", "-nostdin", "-i", str(source), "-map", "0:a:0",
                    "-vn", "-c:a", "pcm_s24le", "-ar", str(rate), "-ac", str(channels),
                    str(destination),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            decoded = probe_audio(destination, ffprobe)
            if decoded["codec"] != "pcm_s24le" or decoded["sample_rate"] != rate or decoded["channels"] != channels:
                raise ValueError("decoded WAV did not match PCM s24le sample rate/channel expectations")
            duration_delta = abs(float(decoded["duration"]) - float(source_info["duration"]))
            if duration_delta > 0.05:
                raise ValueError(f"decoded duration differs from source container by {duration_delta:.6f} seconds")
            manifest.append({
                "local_id": sample_id,
                "relative_path": str(destination),
                "category": row.get("proposed_category", "unknown"),
                "sample_rate": str(rate),
                "channels": str(channels),
                "duration_seconds": f"{decoded['duration']:.9f}",
                "reference_bpm": "",
                "reference_phase_frame": "",
                "important_attack_frames": "",
                "preferred_boundary_frames": "",
                "avoid_cut_intervals_frames": "",
                "permission_note": "Local Apple Loop decode for internal validation; check terms before publishing derived material.",
                "subcategory": row.get("proposed_subcategory", ""),
                "source": row.get("source_library", ""),
                "format": "WAV PCM 24-bit decoded from AAC CAF",
                "expected_characteristics": "Filename/folder candidate hypothesis only; not human-confirmed.",
                "review_status": "unreviewed",
                "notes": "Reserve candidate; loop status, subtype and content remain unconfirmed by a human.",
            })
            report.append({
                "local_id": sample_id,
                "status": "decoded",
                "source_codec": str(source_info["codec"]),
                "decoded_codec": str(decoded["codec"]),
                "sample_rate": str(decoded["sample_rate"]),
                "channels": str(decoded["channels"]),
                "duration_seconds": f"{decoded['duration']:.9f}",
                "source_duration_delta_seconds": f"{duration_delta:.9f}",
                "error": "",
            })
        except (OSError, ValueError, subprocess.CalledProcessError, json.JSONDecodeError) as error:
            destination.unlink(missing_ok=True)
            report.append({
                "local_id": sample_id,
                "status": "failed",
                "source_codec": "",
                "decoded_codec": "",
                "sample_rate": "",
                "channels": "",
                "duration_seconds": "",
                "source_duration_delta_seconds": "",
                "error": str(error),
            })

    if manifest:
        with (pcm_root / "manifest.pcm.local.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=MANIFEST_FIELDS)
            writer.writeheader()
            writer.writerows(manifest)
        with (output_root / "curated_candidates.csv").open("w", newline="", encoding="utf-8") as stream:
            fields = list(all_candidates[0])
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(reserves)
    with (pcm_root / "decode_report.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(report[0]) if report else ["local_id", "status", "error"])
        writer.writeheader()
        writer.writerows(report)
    print(f"Decoded {len(manifest)}/{len(reserves)} reserve candidates to {output_root}")
    return 0 if len(manifest) == len(reserves) else 1


if __name__ == "__main__":
    raise SystemExit(main())
