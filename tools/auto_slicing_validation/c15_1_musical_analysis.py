#!/usr/bin/env python3
"""Consolidate blinded C.15 choices with plan geometry and C.14.2 ranges."""

from __future__ import annotations

import argparse
import csv
import json
from pathlib import Path
from typing import Any

from c14_reference_metrics import C14MetricsError, compare_plan
from c15_musical_usability import CORPUS, SAMPLE_IDS


REVIEW_FILE = CORPUS / "c15-musical-usability/musical_usability_review.json"
MANIFEST_FILE = CORPUS / "c15-musical-usability/listening_corpus.json"
KEY_FILE = CORPUS / "c15-musical-usability/variant_key.json"
ANNOTATIONS_FILE = CORPUS / "c14-reference-boundaries.json"
EXPERIMENTS_FILE = CORPUS / "c13-admission-scoring/experiments.json"
C14_2_FILE = CORPUS / "c14-2-comparative-quality-v3/comparative_quality.json"
DEFAULT_OUTPUT = CORPUS / "c15-1-musical-usability-analysis/analysis"
EXPECTED_PLANS = {"productionBaseline", "C_sensitivity_075_penalty_half", "userPreferred"}


class C15_1Error(ValueError):
    pass


def _no_duplicate_keys(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result = {}
    for key, value in pairs:
        if key in result:
            raise C15_1Error(f"duplicate JSON object key: {key}")
        result[key] = value
    return result


def _read_json(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=_no_duplicate_keys)


def _metrics(boundaries: list[int], annotation: dict[str, Any], experiment_sample: dict[str, Any]) -> dict[str, Any]:
    raw = compare_plan(boundaries, annotation, experiment_sample)
    if not raw.get("computed"):
        raise C15_1Error(f"confirmed reference metrics unavailable for {experiment_sample['id']}")
    cuts_n = len(boundaries) - 2
    hits = raw["matchedRanges"]
    refs_n = raw["referenceRangeCount"]
    precision = hits / cuts_n if cuts_n else 0.0
    recall = hits / refs_n if refs_n else 0.0
    f1 = 2 * precision * recall / (precision + recall) if precision + recall else 0.0
    return {
        "referenceCount": refs_n,
        "hits": hits,
        "missedReferences": raw["missedRanges"],
        "unmatchedCuts": raw["extraCutsNotMatched"],
        "cutsOutsideAllRanges": raw["cutsOutsideAllReferenceRanges"],
        "precision": precision,
        "recall": recall,
        "f1": f1,
        "perReference": raw["perReference"],
    }


def build_analysis(
    review: dict[str, Any], manifest: dict[str, Any], key: dict[str, Any],
    annotations: dict[str, Any], experiments: dict[str, Any], c14_2: dict[str, Any],
) -> dict[str, Any]:
    reviews = review.get("reviews")
    if review.get("schemaVersion") != 1 or not isinstance(reviews, dict):
        raise C15_1Error("unsupported C.15 review schema")
    if set(reviews) != set(SAMPLE_IDS):
        missing, extra = sorted(set(SAMPLE_IDS) - set(reviews)), sorted(set(reviews) - set(SAMPLE_IDS))
        raise C15_1Error(f"review must contain exactly the four C.15 samples; missing={missing}, extra={extra}")
    if manifest.get("schemaVersion") != 1 or key.get("schemaVersion") != 1:
        raise C15_1Error("unsupported C.15 manifest or blind-key schema")
    manifest_samples = {row["sampleId"]: row for row in manifest.get("samples", [])}
    if len(manifest_samples) != len(manifest.get("samples", [])) or set(manifest_samples) != set(SAMPLE_IDS):
        raise C15_1Error("C.15 manifest has duplicate, missing or unexpected samples")
    assignments = key.get("samples", {})
    if set(assignments) != set(SAMPLE_IDS):
        raise C15_1Error("blind key does not contain exactly the C.15 samples")

    exp_by_id = {row["id"]: row for row in experiments.get("samples", [])}
    ann_by_id = {row["localId"]: row for row in annotations.get("samples", [])}
    c14_by_id = {row["id"]: row for row in c14_2.get("samples", [])}
    if not set(SAMPLE_IDS).issubset(exp_by_id) or not set(SAMPLE_IDS).issubset(ann_by_id) or not set(SAMPLE_IDS).issubset(c14_by_id):
        raise C15_1Error("C.13, C.14 or C.14.2 data is missing a selected sample")

    out_samples = []
    flat_rows = []
    for index, sample_id in enumerate(SAMPLE_IDS):
        row = reviews[sample_id]
        assignment = assignments[sample_id]
        if set(assignment) != {"A", "B", "C"} or set(assignment.values()) != EXPECTED_PLANS:
            raise C15_1Error(f"invalid or duplicate A/B/C plan mapping for {sample_id}")
        if row.get("sampleId") != sample_id or row.get("status") != "reviewed":
            raise C15_1Error(f"sample {sample_id} does not contain a valid reviewed record")
        preferred_slot = row.get("preferredVariant", "")
        acceptable_slots = row.get("acceptableVariants", [])
        if preferred_slot and preferred_slot not in {"A", "B", "C"}:
            raise C15_1Error(f"invalid preferred slot for {sample_id}")
        if row.get("allUnsatisfactory"):
            raise C15_1Error(f"unexpected all-unsatisfactory result for reviewed sample {sample_id}")
        if preferred_slot and preferred_slot not in acceptable_slots:
            raise C15_1Error(f"preferred slot is not marked acceptable for {sample_id}")

        corpus_sample = manifest_samples[sample_id]
        source_sample = exp_by_id[sample_id]
        annotation = ann_by_id[sample_id]
        if annotation.get("referenceStatus") != "confirmed":
            raise C15_1Error(f"reference ranges for {sample_id} are not confirmed")
        expected_pcm = {
            "contentHash": source_sample["source"]["contentHash"],
            "sampleRateHz": int(source_sample["source"]["sampleRateHz"]),
            "totalFrames": int(source_sample["source"]["frames"]),
        }
        if corpus_sample.get("pcm") != {
            "contentHash": expected_pcm["contentHash"], "sampleRateHz": expected_pcm["sampleRateHz"],
            "totalFrames": expected_pcm["totalFrames"],
        } or annotation.get("pcm") != expected_pcm:
            raise C15_1Error(f"PCM identity/geometry mismatch for {sample_id}")
        if (int(corpus_sample["sampleRateHz"]) != expected_pcm["sampleRateHz"]
                or int(corpus_sample["channels"]) != int(source_sample["source"]["channels"])):
            raise C15_1Error(f"C.15 sample rate/channel mismatch for {sample_id}")

        plans = corpus_sample["plans"]
        if set(plans) != EXPECTED_PLANS:
            raise C15_1Error(f"unexpected plan set in C.15 corpus for {sample_id}")
        base_cuts = set(plans["productionBaseline"][1:-1])
        combo = next((v for v in source_sample["experiments"] if v["id"] == "C_sensitivity_075_penalty_half"), None)
        if plans["productionBaseline"] != source_sample["productionBaseline"]["boundariesFrames"]:
            raise C15_1Error(f"C.15 baseline plan differs from the fresh C.13 replay for {sample_id}")
        if combo is None or plans["C_sensitivity_075_penalty_half"] != combo["boundariesFrames"]:
            raise C15_1Error(f"C.15 Combination C differs from the fresh C.13 replay for {sample_id}")
        preferred_frames = [entry["preferredFrame"] for entry in annotation["boundaries"]]
        if plans["userPreferred"] != [0, *preferred_frames, expected_pcm["totalFrames"]]:
            raise C15_1Error(f"C.15 User Preferred plan differs from confirmed C.14 frames for {sample_id}")
        selected = []
        for slot in ("A", "B", "C"):
            plan_id = assignment[slot]
            boundaries = plans[plan_id]
            if (not isinstance(boundaries, list) or len(boundaries) < 2
                    or any(isinstance(frame, bool) or not isinstance(frame, int) for frame in boundaries)
                    or boundaries[0] != 0 or boundaries[-1] != expected_pcm["totalFrames"]
                    or any(right <= left for left, right in zip(boundaries, boundaries[1:]))):
                raise C15_1Error(f"plan does not cover PCM for {sample_id}/{slot}")
            if any(right - left < int(corpus_sample["minimumSliceFrames"]) for left, right in zip(boundaries, boundaries[1:])):
                raise C15_1Error(f"plan violates minimum slice duration for {sample_id}/{slot}")
            rate = int(corpus_sample["sampleRateHz"])
            durations = [(right - left) / rate for left, right in zip(boundaries, boundaries[1:])]
            cuts = set(boundaries[1:-1])
            ref_metrics = _metrics(boundaries, annotation, source_sample)
            c14_variant_id = {
                "productionBaseline": "baseline",
                "C_sensitivity_075_penalty_half": "C_sensitivity_075_penalty_half",
            }.get(plan_id)
            c14_variant = None
            if c14_variant_id:
                c14_variant = next(v for v in c14_by_id[sample_id]["variants"] if v["variant"] == c14_variant_id)
                old = c14_variant
                if (old["matched"] != ref_metrics["hits"] or old["missed"] != ref_metrics["missedReferences"]
                        or old["unmatchedCuts"] != ref_metrics["unmatchedCuts"]):
                    raise C15_1Error(f"C.14.2 metrics disagree with C.15 plan for {sample_id}/{plan_id}")
            plan_result = {
                "slot": slot,
                "planId": plan_id,
                "sliceCount": len(boundaries) - 1,
                "boundariesFrames": boundaries,
                "boundariesSeconds": [round(x / rate, 6) for x in boundaries],
                "sliceDurationsSeconds": [round(x, 6) for x in durations],
                "minimumSliceSeconds": round(min(durations), 6),
                "maximumSliceSeconds": round(max(durations), 6),
                "addedCutsVsBaselineFrames": sorted(cuts - base_cuts),
                "removedCutsVsBaselineFrames": sorted(base_cuts - cuts),
                "userPreferredBoundaryMetrics": ref_metrics,
                "c14_2Metrics": ({
                    "hits": c14_variant["matched"], "missedReferences": c14_variant["missed"],
                    "unmatchedCuts": c14_variant["unmatchedCuts"],
                    "precision": c14_variant["precision"], "recall": c14_variant["recall"], "f1": c14_variant["f1"],
                } if c14_variant else None),
            }
            selected.append(plan_result)
            flat_rows.append({
                "sample_id": sample_id, "group": source_sample["category"], "slot": slot,
                "actual_plan": plan_id, "preferred": slot == preferred_slot,
                "acceptable": slot in acceptable_slots, "slice_count": plan_result["sliceCount"],
                "reference_count": ref_metrics["referenceCount"], "hits": ref_metrics["hits"],
                "missed": ref_metrics["missedReferences"], "unmatched_cuts": ref_metrics["unmatchedCuts"],
                "outside_all_ranges": ";".join(map(str, ref_metrics["cutsOutsideAllRanges"])),
                "precision": round(ref_metrics["precision"], 6), "recall": round(ref_metrics["recall"], 6),
                "f1": round(ref_metrics["f1"], 6),
                "boundaries_frames": ";".join(map(str, boundaries)),
                "durations_seconds": ";".join(f"{x:.6f}" for x in durations),
                "added_cuts_frames": ";".join(map(str, plan_result["addedCutsVsBaselineFrames"])),
                "removed_cuts_frames": ";".join(map(str, plan_result["removedCutsVsBaselineFrames"])),
            })

        slot = preferred_slot
        preferred_plan = assignment.get(slot) if slot else None
        plan_order = {slot_name: assignment[slot_name] for slot_name in ("A", "B", "C")}
        group = {"mel-12": "Melodic", "mel-06": "Melodic", "voc-13": "Vocal", "dru-01": "Drums"}[sample_id]
        out_samples.append({
            "sampleId": sample_id, "group": group,
            "preferredSlot": preferred_slot, "preferredPlan": preferred_plan,
            "acceptableSlots": acceptable_slots,
            "acceptablePlans": [assignment[x] for x in acceptable_slots],
            "allUnsatisfactory": row.get("allUnsatisfactory", False),
            "comments": row.get("comments", ""),
            "blindedMapping": plan_order,
            "durationSeconds": corpus_sample["durationSeconds"],
            "sampleRateHz": corpus_sample["sampleRateHz"],
            "referenceRangeCount": len(annotation["boundaries"]),
            "plans": selected,
        })

    choice_counts = {plan: {"preferred": 0, "acceptable": 0} for plan in EXPECTED_PLANS}
    group_counts: dict[str, dict[str, int]] = {}
    for sample in out_samples:
        group_counts.setdefault(sample["group"], {plan: 0 for plan in EXPECTED_PLANS})
        if sample["preferredPlan"]:
            choice_counts[sample["preferredPlan"]]["preferred"] += 1
            group_counts[sample["group"]][sample["preferredPlan"]] += 1
        for plan in set(sample["acceptablePlans"]):
            choice_counts[plan]["acceptable"] += 1
    return {
        "schemaVersion": 1,
        "method": "user selections decoded through saved blinded mapping; frame-range metrics reused C.14.2 one-to-one interval semantics",
        "sampleCount": len(out_samples),
        "reviewedCount": len(out_samples),
        "choiceCounts": choice_counts,
        "preferredPlanCountsByGroup": group_counts,
        "samples": out_samples,
        "flatPlanRows": flat_rows,
        "cautions": [
            "User Preferred Slice Plan is built directly from the same confirmed preferredFrame annotations scored as ranges; its 100% range coverage is tautological and is not an independent quality result.",
            "C.14.2 reference metrics evaluate agreement with personal user-preferred boundary ranges, not universal transient ground truth or sound quality.",
            "The four samples were selected as diagnostics and do not support generalization across a broad corpus.",
        ],
    }


def write_outputs(output: Path, analysis: dict[str, Any]) -> None:
    if output.exists():
        raise C15_1Error(f"refusing to overwrite previous C.15.1 results: {output}")
    output.mkdir(parents=True)
    (output / "musical_usability_analysis.json").write_text(json.dumps(analysis, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    rows = analysis["flatPlanRows"]
    with (output / "plan_comparison.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]) if rows else [])
        writer.writeheader()
        writer.writerows(rows)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--review", type=Path, default=REVIEW_FILE)
    parser.add_argument("--manifest", type=Path, default=MANIFEST_FILE)
    parser.add_argument("--key", type=Path, default=KEY_FILE)
    parser.add_argument("--annotations", type=Path, default=ANNOTATIONS_FILE)
    parser.add_argument("--experiments", type=Path, default=EXPERIMENTS_FILE)
    parser.add_argument("--c14-2", type=Path, default=C14_2_FILE)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    try:
        inputs = [_read_json(path) for path in (args.review, args.manifest, args.key, args.annotations, args.experiments, args.c14_2)]
        analysis = build_analysis(*inputs)
        write_outputs(args.output, analysis)
    except (OSError, json.JSONDecodeError, KeyError, TypeError, C14MetricsError, C15_1Error) as error:
        parser.error(str(error))
    print(f"C.15.1: {analysis['reviewedCount']}/{analysis['sampleCount']} reviewed samples -> {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
