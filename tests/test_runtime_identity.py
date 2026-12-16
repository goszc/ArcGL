import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import runtime_identity as identity
import paired_analysis as analysis


class RuntimeTests(unittest.TestCase):
    def test_components_required(self):
        for missing in [None, *identity.COMMON]:
            common = dict.fromkeys(identity.COMMON - {missing}, "a" * 64)
            lane = dict.fromkeys(identity.LANE, "native")
            record = dict(common=common, lane=lane, sha256=identity.digest([common, lane]))
            self.assertEqual(identity.validate(record, "A", None, None), missing is None)
            self.assertFalse(identity.validate(record, "B", "b" * 64, "c" * 64))

    def test_documentation_scope(self):
        self.assertTrue(identity.documentation(b"reports/example.md"))
        self.assertTrue(identity.documentation(b"PROJECT_STATE.md"))
        for name in (b"tools/run_benchmark.py", b"profiles/device.json", b"src/data.md"):
            self.assertFalse(identity.documentation(name))

    def test_confirmation_lanes(self):
        items = [("primary:A#1", {"runtime_lane": "native"}),
                 ("primary:C#2", {"runtime_lane": "auto"}),
                 ("confirmation:C#1", {"runtime_lane": "auto"})]
        self.assertFalse(analysis.compare_attribute_sets(items))
        items[-1][1]["runtime_lane"] = "changed"
        self.assertTrue(analysis.compare_attribute_sets(items))

    def test_legacy_is_strict(self):
        def attrs(commit, common):
            attempt = {"runtime_identity": {"common": common}} if common else {}
            return analysis.build_attempt_attributes(attempt, {"git": {"commit": commit}})
        self.assertNotEqual(attrs("a", None), attrs("b", None))
        self.assertEqual(attrs("a", "same"), attrs("b", "same"))
        self.assertNotEqual(attrs("a", "same"), attrs("a", "changed"))
