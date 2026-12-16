import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from analyze_calls import analyze


class TraceTests(unittest.TestCase):
    def run_trace(self, count=3, errors=0):
        frames = io.StringIO("end_ns,render_wall_ns\n100,50\n200,60\n")
        calls = io.StringIO(f"# count={count} dropped=0 transform_errors={errors}\n"
                            "start_ns,wall_ns,caller,api\n"
                            "1,2,test,glUseProgram\n"
                            "70,15,test,glMultiDrawElementsIndirectCountARB\n"
                            "155,5,test,glMultiDrawElementsIndirectCountARB\n")
        return analyze(frames, calls)

    def test_measure_only(self):
        data = self.run_trace()
        self.assertNotIn("glUseProgram", data)
        self.assertEqual(data["glMultiDrawElementsIndirectCountARB#1"]["count"], 2)

    def test_refuse_truncated(self):
        self.assertRaises(ValueError, self.run_trace, 4)

    def test_refuse_transform_error(self):
        self.assertRaises(ValueError, self.run_trace, 3, 1)
