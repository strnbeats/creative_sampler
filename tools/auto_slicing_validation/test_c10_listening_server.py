import csv
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from http.server import ThreadingHTTPServer
from pathlib import Path
from threading import Thread
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from c10_listening_server import (
    C10Error, CHOICES, DECISIONS_FILE, DecisionStore, SAMPLE_IDS,
    UI_FILE, load_dataset, make_handler,
)


class C10ListeningServerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dataset = load_dataset()

    def test_pcm_identity_and_saved_plan_variants_match_for_three_cases(self):
        self.assertEqual(tuple(self.dataset), SAMPLE_IDS)
        expected_variants = {
            "mel-12": {"baseline", "penalty_none", "sensitivity_0_75", "sensitivity_0_90"},
            "voc-13": {"baseline", "sensitivity_0_75"},
            "mel-06": {"baseline", "sensitivity_0_65", "sensitivity_0_75", "sensitivity_0_90"},
        }
        for sample_id, case in self.dataset.items():
            self.assertEqual(case["plans"].keys(), expected_variants[sample_id])
            self.assertEqual(len(case["contentHash"]), len("dual64:") + 32)
            self.assertEqual(case["bitsPerSample"], 24)
            for plan in case["plans"].values():
                boundaries = plan["boundaries"]
                self.assertEqual(boundaries[0], 0)
                self.assertEqual(boundaries[-1], case["frames"])
                self.assertEqual(plan["sliceCount"], len(boundaries) - 1)
                self.assertTrue(all(left < right for left, right in zip(boundaries, boundaries[1:])))

    def test_default_ab_plans_have_distinct_boundaries_in_all_cases(self):
        for sample_id, case in self.dataset.items():
            with self.subTest(sample_id=sample_id):
                baseline = case["plans"]["baseline"]
                alternate = case["plans"]["sensitivity_0_75"]
                self.assertNotEqual(baseline["boundaries"], alternate["boundaries"])
                self.assertNotEqual(baseline["sliceCount"], alternate["sliceCount"])
                self.assertEqual(baseline["boundaries"][0], alternate["boundaries"][0])
                self.assertEqual(baseline["boundaries"][-1], alternate["boundaries"][-1])

    def test_player_playback_routes_each_side_through_its_selected_plan(self):
        player = UI_FILE.read_text(encoding="utf-8")
        # Keep the browser-side playback contract explicit: sequence A/B must
        # start from that side's selected plan and continue within that plan;
        # individual-slice playback must use the matching plan and selection.
        self.assertIn(
            'async function playSequence(which){const p=plan(which);if(p?.slices.length)'
            'await startSegment("plan",$("plan"+which).value,0,p.slices[0].startFrame,p.slices[0].endFrame,true)}',
            player,
        )
        self.assertIn(
            'const next=index+1,items=state.case.plans[planName].slices;',
            player,
        )
        self.assertIn(
            'async function playSelected(which){const p=plan(which),i=state.selected[which],s=p?.slices[i];'
            'if(s)await startSegment("plan",$("plan"+which).value,i,s.startFrame,s.endFrame,false)}',
            player,
        )

    def test_waveform_receives_selected_plan_frames_after_sample_and_plan_switches(self):
        player = UI_FILE.read_text(encoding="utf-8")
        if not shutil.which("node"):
            self.skipTest("Node.js is required to execute the browser-side waveform helpers.")

        def function_source(name):
            match = re.search(
                rf"^    function {name}\([^\n]*\)\{{.*?^    \}}",
                player,
                flags=re.MULTILINE | re.DOTALL,
            )
            self.assertIsNotNone(match, f"Could not find browser helper {name}().")
            return match.group(0)

        self.assertIn("const {boundariesA,boundariesB}=waveformBoundaryData()", player)
        node_script = "\n".join((
            "const cases = JSON.parse(require('fs').readFileSync(0, 'utf8'));",
            "const state = {case: null};",
            "const selected = {};",
            "const $ = id => ({value: selected[id]});",
            "function plan(which){return state.case?.plans[$('plan'+which).value]}",
            function_source("resolvePlanName"),
            function_source("waveformBoundaryData"),
            "const output = {};",
            "for (const [id, sample] of Object.entries(cases)) {",
            "  state.case = sample;",
            "  const names = Object.keys(sample.plans);",
            "  selected.planA = resolvePlanName('A', 'sensitivity_0_90', names, true);",
            "  selected.planB = resolvePlanName('B', 'sensitivity_0_90', names, true);",
            "  const defaults = waveformBoundaryData();",
            "  selected.planB = 'baseline';",
            "  const samePlan = waveformBoundaryData();",
            "  selected.planB = 'sensitivity_0_75';",
            "  output[id] = {planA:selected.planA, planB:selected.planB, defaults, samePlan, switched:waveformBoundaryData()};",
            "}",
            "process.stdout.write(JSON.stringify(output));",
        ))
        samples = {
            sample_id: {
                "plans": {
                    name: {"boundaries": plan["boundaries"], "slices": plan["slices"]}
                    for name, plan in case["plans"].items()
                }
            }
            for sample_id, case in self.dataset.items()
        }
        result = subprocess.run(
            [shutil.which("node"), "-e", node_script],
            input=json.dumps(samples),
            text=True,
            capture_output=True,
            check=True,
        )
        output = json.loads(result.stdout)

        for sample_id, case in self.dataset.items():
            with self.subTest(sample_id=sample_id):
                actual = output[sample_id]
                self.assertEqual((actual["planA"], actual["planB"]), ("baseline", "sensitivity_0_75"))
                self.assertEqual(actual["defaults"]["boundariesA"], case["plans"]["baseline"]["boundaries"][1:-1])
                self.assertEqual(actual["defaults"]["boundariesB"], case["plans"]["sensitivity_0_75"]["boundaries"][1:-1])
                self.assertEqual(actual["defaults"]["sliceCountA"], case["plans"]["baseline"]["sliceCount"])
                self.assertEqual(actual["defaults"]["sliceCountB"], case["plans"]["sensitivity_0_75"]["sliceCount"])
                self.assertEqual(actual["samePlan"]["boundariesA"], actual["samePlan"]["boundariesB"])
                self.assertNotEqual(actual["switched"]["boundariesA"], actual["switched"]["boundariesB"])

    def test_player_save_posts_the_defined_approximate_boundary_field(self):
        player = UI_FILE.read_text(encoding="utf-8")
        if not shutil.which("node"):
            self.skipTest("Node.js is required to execute the browser-side save handler.")
        match = re.search(
            r"^    async function saveDecision\(\)\{.*?^    \}",
            player,
            flags=re.MULTILINE | re.DOTALL,
        )
        self.assertIsNotNone(match, "Could not find browser saveDecision() handler.")
        node_script = "\n".join((
            "const state = {case:{id:'mel-12'}, decisions:[]};",
            "const elements = {approxTimes:{value:'0.8, 1.7'}, saveDecision:{}, saveState:{},",
            "  planA:{value:'baseline'}, planB:{value:'sensitivity_0_75'}, comments:{value:'test note'}};",
            "const $ = id => elements[id];",
            "const document = {querySelector:() => ({value:'A better'})};",
            "const requests = [];",
            "async function fetch(url, options){requests.push({url, options}); return {ok:true, json:async()=>({decision:{comparison_id:'mel-12|baseline|sensitivity_0_75', choice:'A better'}})}}",
            "function loadDecision(){} function updateSaveButton(){} function showError(message){throw Error(message)}",
            match.group(0),
            "saveDecision().then(()=>process.stdout.write(JSON.stringify(JSON.parse(requests[0].options.body))));",
        ))
        result = subprocess.run(
            [shutil.which("node"), "-e", node_script],
            text=True,
            capture_output=True,
            check=True,
        )
        payload = json.loads(result.stdout)
        self.assertEqual(payload["sampleId"], "mel-12")
        self.assertEqual(payload["planA"], "baseline")
        self.assertEqual(payload["planB"], "sensitivity_0_75")
        self.assertEqual(payload["approxBoundaryTimesSeconds"], [0.8, 1.7])

    def test_comparison_decisions_are_upserted_without_losing_other_pairs(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "c10-listening-decisions.csv"
            store = DecisionStore(path)
            first = store.save({
                "sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75",
                "choice": CHOICES[0], "comments": "attack clean; keep the phrase",
            }, self.dataset)
            store.save({
                "sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_90",
                "choice": CHOICES[4], "comments": "unclear",
            }, self.dataset)
            updated = store.save({
                "sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75",
                "choice": CHOICES[2], "comments": "both usable",
            }, self.dataset)
            rows = store.list()
            self.assertEqual(len(rows), 2)
            self.assertEqual(updated["comparison_id"], first["comparison_id"])
            self.assertEqual(next(r for r in rows if r["comparison_id"] == first["comparison_id"])["choice"], CHOICES[2])
            with path.open(newline="", encoding="utf-8") as stream:
                persisted = list(csv.DictReader(stream))
            self.assertEqual(len(persisted), 2)
            self.assertEqual(persisted[0]["comments"], "both usable")

    def test_unknown_sample_plan_choice_and_same_plan_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            store = DecisionStore(Path(temp) / "review.csv")
            attempts = [
                {"sampleId": "../mel-12", "planA": "baseline", "planB": "sensitivity_0_75", "choice": CHOICES[0]},
                {"sampleId": "mel-12", "planA": "baseline", "planB": "../../outside", "choice": CHOICES[0]},
                {"sampleId": "mel-12", "planA": "baseline", "planB": "baseline", "choice": CHOICES[0]},
                {"sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75", "choice": "Accept"},
            ]
            for payload in attempts:
                with self.subTest(payload=payload), self.assertRaises(C10Error):
                    store.save(payload, self.dataset)
            self.assertFalse(store.path.exists())

    def test_approximate_times_are_saved_only_as_provisional_ranges(self):
        with tempfile.TemporaryDirectory() as temp:
            store = DecisionStore(Path(temp) / "decisions.csv")
            row = store.save({
                "sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75",
                "choice": CHOICES[4], "comments": "", "approxBoundaryTimesSeconds": [0.8, 1.7],
            }, self.dataset)
            ranges = json.loads(row["provisional_reference_ranges_json"])
            self.assertEqual(len(ranges), 2)
            self.assertTrue(all(r["confirmationStatus"] == "provisional" for r in ranges))
            self.assertTrue(all(r["provenance"]["kind"] == "user" for r in ranges))
            self.assertEqual(ranges[0]["preferredFrame"], 35280)
            with self.assertRaises(C10Error):
                store.save({
                    "sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75",
                    "choice": CHOICES[4], "approxBoundaryTimesSeconds": [3.75],
                }, self.dataset)

    def test_local_api_exposes_only_fixed_samples_and_audio_ids(self):
        with tempfile.TemporaryDirectory() as temp:
            store = DecisionStore(Path(temp) / "decisions.csv")
            server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(self.dataset, store, UI_FILE))
            thread = Thread(target=server.serve_forever, daemon=True)
            thread.start()
            base = f"http://127.0.0.1:{server.server_port}"
            try:
                cases = json.loads(urlopen(base + "/api/samples", timeout=3).read())
                self.assertEqual([case["id"] for case in cases], list(SAMPLE_IDS))
                self.assertTrue(all("audioPath" not in case for case in cases))
                sample = json.loads(urlopen(base + "/api/case?id=mel-12", timeout=3).read())
                self.assertEqual(sample["plans"]["sensitivity_0_75"]["boundaries"], [0, 46768, 61948, 129532, 165375])
                audio = urlopen(base + "/api/audio?id=mel-12", timeout=3)
                self.assertEqual(audio.headers.get_content_type(), "audio/wav")
                self.assertTrue(audio.read(4).startswith(b"RIFF"))
                request = Request(
                    base + "/api/decision",
                    data=json.dumps({"sampleId": "mel-12", "planA": "baseline", "planB": "sensitivity_0_75",
                                     "choice": CHOICES[0], "comments": "HTTP save"}).encode(),
                    headers={"Content-Type": "application/json"}, method="POST",
                )
                saved = json.loads(urlopen(request, timeout=3).read())
                self.assertTrue(saved["saved"])
                self.assertTrue(store.path.is_file())
                with self.assertRaises(HTTPError) as error:
                    urlopen(base + "/api/audio?id=../runner-primary/mel-12/result.json", timeout=3)
                error.exception.close()
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=3)
        self.assertNotEqual(DECISIONS_FILE, Path("tests/fixtures/auto_slicing/results/corpus-curation/runner-primary/human_review.csv").resolve())


if __name__ == "__main__":
    unittest.main()
