"""python -I -B tests/voice_trial_diagnostics_test.py

Small synthetic fixtures only. No ASR, recording, system settings or network.
"""
from itertools import combinations, product
from pathlib import Path
import runpy
import unittest


api = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/voice_trial_diagnostics.py'))


def meter(pcm, step=1600):
    value = api['InputLevel']()
    for start in range(0, len(pcm), step):
        value.accept(pcm[start:start + step])
    return value


class LevelTests(unittest.TestCase):
    def test_boundaries(self):
        for value, expected in ((0, False), (7, False), (8, True), (-8, True),
                                (255, True), (-256, False), (-32768, False)):
            self.assertEqual(meter([value] * 16000).weak(), expected)
        self.assertFalse(meter([64] * 15999).weak())
        self.assertTrue(meter([64] * 16000 + [2047]).weak())
        self.assertFalse(meter([64] * 16000 + [-2048]).weak())
        self.assertTrue(meter([0] * 16000 + [16] * 400).weak())
        self.assertFalse(meter([0] * 16000 + [16] * 399).weak())

    def test_integer_energy_chunk_independence(self):
        data = [0, -32768, 32767, 0] * 4161 + [13, 8]
        expected = {'frames': len(data), 'peak': 32768,
                    'maxBlockSquares': (32768 ** 2 + 32767 ** 2) * 400}
        for n in (1, 731, 1599, 1600, 2048, len(data)):
            self.assertEqual(meter(data, n).stats(), expected)
        for bad in (32768, -32769, False, 0.25):
            self.assertRaises(ValueError, meter, [bad])

    def test_only_clean_empty_trials(self):
        quiet = meter([64, -64] * 8000)
        row = dict(frames=16000, firstFrame=-1, changes=0, first='', last='', raw='',
                   hiddenBlocks=0, restarts=0, start=0, end=16000, veto=False)
        self.assertTrue(quiet.empty_hint(row, ended_normally=True))
        self.assertFalse(quiet.empty_hint(row, ended_normally=False))
        for field, value in dict(firstFrame=1, changes=2, first='x', last='ok', raw=' ',
                                 hiddenBlocks=1, restarts=1, start=1, end=15999, veto=True).items():
            self.assertFalse(quiet.empty_hint({**row, field: value}, ended_normally=True))
        with self.assertRaises(ValueError):
            quiet.empty_hint(dict(row, frames=10), ended_normally=True)


class AlternativeTests(unittest.TestCase):
    def test_reversible_spans(self):
        for raw, expected in [('读出 F G H。', '读出 FGH。'), ('彩色G T Q设备', '彩色GTQ设备'),
                              ('𝄞 The G R T P cable', '𝄞 The GRTP cable'),
                              ('W O R D S E E D', 'WORDSEED')]:
            choice = api['spelling_alternative'](raw)
            self.assertEqual(choice['rendered'], expected)
            i = choice['start']
            self.assertEqual(expected[:i] + choice['original'] +
                             expected[i + len(choice['merged']):], raw)
            self.assertEqual(raw[i:choice['end']], choice['original'])

    def test_no_partial_merge(self):
        for raw in ('', 'S V', 'N N N', 'A B C D E F G H I', 'Z y F G H', 'Z  F G H',
                    'K L M\u00a0N', 'K L M\nN', 'D V G 和 H T L', 'B C D-E', 'D/E F G',
                    'H G J 8', 'E F G.com', 'G H J_1', 'X Y Z@host', '汉B C D’',
                    'éA B C', 'A B C\u0301', 'A B C#', 'A B C🙂', 'U\tA B C'):
            self.assertIsNone(api['spelling_alternative'](raw), raw)


def exhaustive(ref, hyp):
    # Independent brute-force oracle. A common subsequence of maximum length
    # may be realized by different occurrences of the same reference word.
    for size in range(min(len(ref), len(hyp)), -1, -1):
        options = {''.join(p) for p in combinations(hyp, size)}
        winners = [set(ix) for ix in combinations(range(len(ref)), size)
                   if ''.join(ref[i] for i in ix) in options]
        if winners:
            always, ever = set.intersection(*winners), set.union(*winners)
            return ['matched' if i in always else 'ambiguous' if i in ever else
                    'out-of-order' if w in hyp else 'absent' for i, w in enumerate(ref)]


class AlignmentTests(unittest.TestCase):
    def test_exhaustive_two_symbol_sequences(self):
        seqs = [s for n in range(5) for s in product('ab', repeat=n)]
        for ref, hyp in product(seqs, repeat=2):
            self.assertEqual(api['_position_states'](ref, hyp), exhaustive(ref, hyp), (ref, hyp))

    def test_multiplicity_and_ambiguity(self):
        q = api['english_steps']('go去go on', '', 'go go', 'go on')
        self.assertEqual((q['target'], q['last'], q['matched']), (3, 2, 2))
        self.assertEqual((q['added'], q['lost']), (['on'], ['go']))
        self.assertEqual([p['final'] for p in q['positions']], ['ambiguous', 'ambiguous', 'matched'])
        self.assertEqual([p['where'] for p in q['positions']], ['first', 'internal', 'last'])

    def test_boundary_diagnosis_never_counts_as_hit(self):
        q = api['english_steps']('tea cup', '', 'tea', 'teacup')
        self.assertTrue(q['sameLetterStream'])
        self.assertEqual(q['matched'], 0)
        self.assertEqual(q['lost'], ['tea'])
        self.assertEqual(api['english_steps']('茶', '', '', '茶')['positions'], [])
        self.assertEqual(api['english_steps']('茶 tea', '', '', 'tea')['positions'][0]['where'], 'only')


if __name__ == '__main__':
    unittest.main(verbosity=2)
