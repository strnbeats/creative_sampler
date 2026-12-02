import json
import tempfile
import unittest
from pathlib import Path

from c15_1_musical_analysis import C15_1Error, _no_duplicate_keys, build_analysis, write_outputs
from c15_musical_usability import SAMPLE_IDS


def _fixtures():
    samples, reviews, annotations, c13_samples, c14_samples = [], {}, [], [], []
    key = {"schemaVersion": 1, "samples": {}}
    for sample_id in SAMPLE_IDS:
        frames = 100
        baseline = [0, 25, 100]
        combo = [0, 25, 50, 100]
        preferred = [0, 25, 75, 100]
        pcm = {"contentHash": f"hash-{sample_id}", "sampleRateHz": 100, "totalFrames": frames}
        samples.append({"sampleId": sample_id, "pcm": pcm, "sampleRateHz": 100, "channels": 2,
                        "minimumSliceFrames": 6, "durationSeconds": 1.0,
                        "plans": {"productionBaseline": baseline,
                                  "C_sensitivity_075_penalty_half": combo,
                                  "userPreferred": preferred}})
        key["samples"][sample_id] = {"A": "C_sensitivity_075_penalty_half",
                                     "B": "productionBaseline", "C": "userPreferred"}
        reviews[sample_id] = {"sampleId": sample_id, "status": "reviewed", "preferredVariant": "C",
                             "acceptableVariants": ["A", "C"], "allUnsatisfactory": False,
                             "comments": f"comment {sample_id}"}
        annotations.append({"localId": sample_id, "referenceStatus": "confirmed", "pcm": pcm,
                            "boundaries": [{"minFrame": 20, "maxFrame": 30, "preferredFrame": 25,
                                            "confirmationStatus": "confirmed", "provenance": {"comment": ""}},
                                           {"minFrame": 70, "maxFrame": 80, "preferredFrame": 75,
                                            "confirmationStatus": "confirmed", "provenance": {"comment": ""}}]})
        c13_samples.append({"id": sample_id, "category": "test", "source": {"contentHash": pcm["contentHash"],
                            "sampleRateHz": 100, "channels": 2, "frames": frames},
                            "productionBaseline": {"boundariesFrames": baseline},
                            "experiments": [{"id": "C_sensitivity_075_penalty_half", "boundariesFrames": combo}]})
        c14_samples.append({"id": sample_id, "variants": [
            {"variant": "baseline", "matched": 1, "missed": 1, "unmatchedCuts": 0,
             "precision": 1.0, "recall": 0.5, "f1": 2 / 3},
            {"variant": "C_sensitivity_075_penalty_half", "matched": 1, "missed": 1,
             "unmatchedCuts": 1, "precision": 1 / 3, "recall": 0.5, "f1": 0.4}]})
    return (
        {"schemaVersion": 1, "reviews": reviews},
        {"schemaVersion": 1, "samples": samples},
        key,
        {"schemaVersion": 1, "coordinateSystem": "pcm_frames", "samples": annotations},
        {"schemaVersion": 1, "samples": c13_samples},
        {"schemaVersion": 1, "samples": c14_samples},
    )


class C15_1MusicalAnalysisTests(unittest.TestCase):
    def test_blind_mapping_and_user_choices_resolve_to_correct_plans(self):
        result = build_analysis(*_fixtures())
        for sample in result["samples"]:
            self.assertEqual(sample["preferredPlan"], "userPreferred")
            self.assertEqual(sample["plans"][0]["planId"], "C_sensitivity_075_penalty_half")
            self.assertEqual(sample["plans"][0]["sliceCount"], 3)
            self.assertEqual(sample["plans"][1]["sliceCount"], 2)
            self.assertEqual(sample["plans"][2]["userPreferredBoundaryMetrics"]["hits"], 2)
            self.assertEqual(sample["comments"], f"comment {sample['sampleId']}")
        self.assertEqual(result["choiceCounts"]["userPreferred"]["preferred"], 4)

    def test_rejects_mismatch_between_review_plan_and_c13_replay(self):
        fixtures = list(_fixtures())
        fixtures[1]["samples"][0]["plans"]["productionBaseline"] = [0, 40, 100]
        with self.assertRaisesRegex(C15_1Error, "baseline plan differs"):
            build_analysis(*fixtures)

    def test_rejects_duplicate_json_object_keys(self):
        with self.assertRaisesRegex(C15_1Error, "duplicate JSON object key"):
            json.loads('{"A": 1, "A": 2}', object_pairs_hook=_no_duplicate_keys)

    def test_output_is_not_overwritten(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            output = Path(temp_dir) / "results"
            output.mkdir()
            with self.assertRaisesRegex(C15_1Error, "refusing to overwrite"):
                write_outputs(output, {"flatPlanRows": []})


if __name__ == "__main__":
    unittest.main()
