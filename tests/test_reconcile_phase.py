import copy
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import reconcile_phase as phase


class EvidenceTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        (self.folder / "raw").mkdir()
        self.schedule = phase.matrix.build_schedule_document(3965156792, list("ABC"), 3)
        self.m = dict(config=copy.deepcopy(self.schedule), schedule=copy.deepcopy(self.schedule),
                      status="completed", exclusions={"count": 0}, not_run_launches=[], attempts=[])
        for entry in self.schedule["launches"]:
            bid = str(entry["launch_index"])
            data = json.dumps({"runs": [{"benchmark_id": bid, "result": {"benchmark_id": bid}}]}).encode()
            path = "raw/" + bid
            (self.folder / path).write_bytes(data)
            ref = dict(path=path, sha256=hashlib.sha256(data).hexdigest())
            self.m["attempts"].append(dict(entry, status="valid", valid=True, raw_result=ref))

    def verify(self):
        return phase.verify(self.folder, self.m, self.schedule, 3965156792, "ABC")

    def test_actual_order(self):
        self.assertEqual(self.verify(), "BCAACBBACCABABCCBA")

    def test_tampering(self):
        original = self.m
        for field in ("seed", "blocks", "variants", "launches"):
            for source in ("config", "schedule"):
                if field == "launches" and source == "config":
                    continue
                with self.subTest(field=field, source=source), self.assertRaises(ValueError):
                    self.m = copy.deepcopy(original)
                    self.m[source][field] = None
                    self.verify()
        for field in ("launch_index", "block", "half", "position_in_half", "variant", "valid", "status"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.m = copy.deepcopy(original)
                self.m["attempts"][0][field] = None
                self.verify()

    def test_duplicate(self):
        a = self.m["attempts"]
        a[1]["raw_result"] = a[0]["raw_result"]
        self.assertRaises(ValueError, self.verify)

    def test_path_escape(self):
        self.m["attempts"][0]["raw_result"]["path"] = "raw/../secret"
        self.assertRaises(ValueError, self.verify)

    def test_truncated(self):
        self.m["attempts"].pop()
        self.assertRaises(ValueError, self.verify)

    def test_changed_bytes(self):
        (self.folder / "raw/1").write_bytes(b"{}")
        self.assertRaises(ValueError, self.verify)

    def test_schedule(self):
        self.schedule["launches"].reverse()
        self.assertRaises(ValueError, self.verify)
