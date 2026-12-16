from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import run_ab_matrix as matrix
import runtime_identity as identity


class RasterLane(unittest.TestCase):
    def test_only_d(self):
        flag = matrix.resolve_d_flag("raster_election", None)
        variants = matrix.build_variant_definitions(list("ABCD"), Path("arcgl_gl.dll"),
                                                    d_flag=flag, c_workaround="auto")
        self.assertEqual(variants["C"]["arcgl_cfg"], variants["D"]["arcgl_cfg"])
        for key, spec in variants.items():
            text = "[General]\nJvmArgs=-Darcgl.headless=true\n"
            plan = matrix.summarize_planned_variant(text, spec)
            self.assertEqual("-Darcgl.experimental.rasterElection=true" in plan["jvm_args_tokens"], key == "D")

    def test_missing_proof(self):
        common = dict.fromkeys(identity.COMMON, "a" * 64)
        lane = dict.fromkeys(identity.LANE, "b" * 64)
        rec = dict(common=common, lane=lane, sha256=identity.digest([common, lane]))
        self.assertFalse(identity.validate(rec, "D", "b" * 64, "b" * 64, True))

    def test_transition_after_d(self):
        initial = "[General]\nJvmArgs=-Darcgl.headless=true\n"
        d = matrix.update_instance_cfg_text(initial, "x", raster_election=True)
        b = matrix.update_instance_cfg_text(d, "x", transitioning=True)
        self.assertNotIn("rasterElection", b)
        self.assertIn("headless=true", b)

    def test_existing_override(self):
        with self.assertRaises(matrix.UsageError):
            matrix.update_instance_cfg_text("[General]\nJvmArgs=-Darcgl.experimental.rasterElection=true\n", None)
