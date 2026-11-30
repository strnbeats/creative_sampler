import csv
import tempfile
import unittest
from pathlib import Path

from consolidate_c11_evaluation import (
    ConsolidationError,
    c9_sensitivity_rows,
    has_review_data,
    unique_by_id,
)


class C11EvaluationConsolidationTests(unittest.TestCase):
    def test_unreviewed_template_is_not_counted_as_user_feedback(self):
        self.assertFalse(has_review_data({"review_status": "unreviewed", "transient_verdict": "", "comments": ""}))
        self.assertTrue(has_review_data({"review_status": "unreviewed", "transient_comments": "no slices"}))

    def test_c9_sensitivity_rows_use_variant_and_candidate_replay(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "summary.csv"
            fields = ["sample_id", "strategy", "variant", "baseline_slices", "experiment_slices"]
            rows = [
                {"sample_id": "mel-12", "strategy": "transient", "variant": "baseline", "baseline_slices": "2", "experiment_slices": "2"},
                {"sample_id": "mel-12", "strategy": "transient_candidate_replay", "variant": "sensitivity_0_75", "baseline_slices": "2", "experiment_slices": "4"},
                {"sample_id": "voc-13", "strategy": "transient_candidate_replay", "variant": "sensitivity_0_90", "baseline_slices": "1", "experiment_slices": "2"},
            ]
            with path.open("w", encoding="utf-8", newline="") as handle:
                writer = csv.DictWriter(handle, fieldnames=fields)
                writer.writeheader()
                writer.writerows(rows)

            result = c9_sensitivity_rows(path)

        self.assertEqual(list(result), ["mel-12"])
        self.assertEqual(result["mel-12"]["experiment_slices"], "4")

    def test_duplicate_review_ids_are_rejected(self):
        rows = [{"local_id": "mel-12"}, {"local_id": "mel-12"}]
        with self.assertRaises(ConsolidationError):
            unique_by_id(rows, "local_id", Path("review.csv"))


if __name__ == "__main__":
    unittest.main()
