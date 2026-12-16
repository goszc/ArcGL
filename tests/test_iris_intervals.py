import unittest

from tools.iris_intervals import analyze


class IrisTest(unittest.TestCase):
    def test_nested(self):
        result = analyze(["IrisTicks 8,0,outside|8,1000000,parent|",
                          "IrisTicks 8,2000000,parent/child|8,5000000,parent|8,6000000,END|"])
        self.assertEqual(result["exclusive_ms_per_frame"],
                         {"outside": 1, "parent": 2, "parent/child": 3})

    def test_bad_samples(self):
        for text in ["", "IrisTicks 1,0,outside|", "Iris query overflow",
                     "IrisTicks 1,5,outside|1,4,END|"]:
            with self.assertRaises(ValueError):
                analyze([text])
