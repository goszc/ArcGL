import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import analyze_overhead as study


class StudyTests(unittest.TestCase):
    def test_mirrored_rounds(self):
        plan = study.schedule()
        rounds = [plan[i:i+5] for i in range(0, 50, 5)]
        for row in rounds:
            self.assertEqual(sorted(row), list(range(5)))
        for a, b in study.CONTRASTS:
            self.assertEqual(sum(row.index(a) < row.index(b) for row in rounds), 5)
        for i in range(5):
            for v in range(5):
                self.assertEqual(sum(r[i] == v for r in rounds), 2)

    def test_interrupted_round(self):
        rows = [{v: dict(fps=100, p99=10, dropped=0) for v in range(5)} for _ in range(10)]
        rows[1][1]["fps"] = 80
        result = study.summarize(rows)["comparisons"]["timing4/frame"]
        self.assertLess(result["fps"][0], 0)
        self.assertEqual(result["fps_without_interrupted_round"], [0, 0, 0])
