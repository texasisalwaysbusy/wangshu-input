"""Small artificial lattices. No ASR runtime, microphone, text store or files."""
from pathlib import Path
import runpy
import unittest


audit = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/speech_search_trace.py"))
trace_words = audit["trace_words"]
TOKENS = ["<blank>", "<sos/eos>", "<unknown>", "▁TO", "DAY", "▁GO", "▁", "你"]


class LatticeTests(unittest.TestCase):
    @staticmethod
    def sample():
        # Frame 0 keeps TO and GO. At frame 1 TO becomes TODAY, while GO
        # ends in a space. TO with a space is cut. At frame 2 GO vanishes
        # from the final kept paths. No synthetic path contains both words.
        return dict(symbols=8, width=2, observe=3, frames=3,
                    edges=[[3, 5, 0], [4, 14, 6], [0, 7, 8]],
                    terminal=[{"ids":[3, 4], "raw":"TODAY"},
                              {"ids":[3, 4, 7], "raw":"TODAY你"}])

    def test_seen_cut_and_unfinished_are_distinct(self):
        maxima, examples = trace_words(self.sample(), TOKENS)
        self.assertEqual(maxima["terminal"], {"today": 1})
        self.assertEqual(maxima["survived"], {"go": 1, "today": 1})
        self.assertEqual(maxima["pruned"], {"to": 1})
        self.assertEqual(maxima["tentative"]["to"], 1)
        self.assertEqual(examples["pruned"]["to"], [1, 3])

    def test_merge_blank_and_unknown_before_indexing_next_parent(self):
        row = dict(symbols=8, width=2, observe=2, frames=3,
                   edges=[[3, 0], [0, 2], [3, 7]],
                   terminal=[{"ids":[3, 3], "raw":"TO TO"},
                             {"ids":[3, 7], "raw":"TO你"}])
        maxima, _ = trace_words(row, TOKENS)
        self.assertEqual(maxima["terminal"], {"to": 2})
        self.assertEqual(maxima["survived"], {"to": 1})

    def test_reject_invalid_input(self):
        for case in ("frame", "symbol", "illegal", "duplicate", "ids", "text"):
            row = self.sample()
            if case == "frame":
                row["frames"] = 1
            elif case == "symbol":
                row["symbols"] = 5
            elif case == "illegal":
                row["edges"][0][2] = 8
            elif case == "duplicate":
                row["edges"][1][2] = 4
            elif case == "ids":
                row["terminal"][0]["ids"] = [5]
            else:
                row["terminal"][0]["raw"] = "TO DAY"
            with self.subTest(case=case), self.assertRaises(ValueError):
                trace_words(row, TOKENS)


if __name__ == "__main__":
    unittest.main()
