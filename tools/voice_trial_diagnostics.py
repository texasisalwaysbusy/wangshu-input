"""Developer diagnostics for approved, in-memory paired voice trials.

This module performs no I/O and does not choose or replace an ASR result.
Keep raw scores and assumptions separate. No user data or held-out material.
"""
from collections import Counter
import re


class InputLevel:
    """Constant-space PCM16 meter, before padding, for 16 kHz mono trials."""

    BLOCK = 1600

    def __init__(self):
        self.frames = self.peak = self._energy = self._maximum = 0

    def accept(self, samples):
        """Accept consecutive integer samples, independent of callback size."""
        for sample in samples:
            if type(sample) is not int or not -32768 <= sample <= 32767:
                raise ValueError('expected signed PCM16')
            self.peak = max(self.peak, abs(sample))
            self._energy += sample * sample
            self.frames += 1
            if self.frames % self.BLOCK == 0:
                self._maximum = max(self._maximum, self._energy)
                self._energy = 0

    def stats(self):
        # A partial 100 ms window counts as zero-padded. This never feeds ASR.
        return {'frames': self.frames, 'peak': self.peak,
                'maxBlockSquares': max(self._maximum, self._energy)}

    def weak(self):
        """Engineering hypothesis for uncommitted, empty trials, not VAD."""
        return (self.frames >= 16000 and self.peak < 2048
                and 8 ** 2 * self.BLOCK <= self.stats()['maxBlockSquares'] < 256 ** 2 * self.BLOCK)

    def empty_hint(self, row, *, ended_normally):
        """Only apply to a successfully closed, wholly visible uncut trial."""
        if row['frames'] != self.frames:
            raise ValueError('trial frame count mismatch')
        return bool(ended_normally is True and self.weak()
                    and row['firstFrame'] == -1 and row['changes'] == 0
                    and not any(row[k] for k in ('first', 'last', 'raw', 'hiddenBlocks',
                                                 'restarts', 'start', 'veto'))
                    and row['end'] == self.frames)


# Deliberately consume runs of lowercase and irregularly separated letters too:
# never select a well-formed part of a malformed spelling or long enumeration.
_LETTERS = re.compile(r'(?<![a-zA-Z])[a-zA-Z](?:\s+[a-zA-Z]){2,}(?![a-zA-Z])')
_NATURAL = re.compile(r'[ ，。！？、；：,.!?;:\u3400-\u4dbf\u4e00-\u9fff]')
_UNSAFE = re.compile(r"[\d_#%&/+\\=@\x60\-’'<>~|$\x00-\x1f]|\w\.\w|[^\S ]")


def spelling_alternative(raw):
    """One optional rendering for review only. Letter lists are ambiguous.

    Never change other characters or score this suggestion as recognized audio.
    Indexes are Python code points. No native editor offsets are computed.
    """
    if _UNSAFE.search(raw):
        return None
    runs = list(_LETTERS.finditer(raw))
    if len(runs) != 1:
        return None
    match = runs[0]
    if not re.fullmatch(r'[A-Z](?: [A-Z]){2,7}', match.group()):
        return None
    start, end = match.span()
    for pos in (start - 1, end):
        if 0 <= pos < len(raw) and not _NATURAL.fullmatch(raw[pos]):
            return None
    merged = match.group().replace(' ', '')
    if len(set(merged)) < 2:
        return None
    return {'start': start, 'end': end, 'original': match.group(), 'merged': merged,
            'rendered': raw[:start] + merged + raw[end:]}


def _tokens(normalized):
    return re.findall('[a-z]+', normalized)


def _ordered_prefix(left, right):
    """Longest common subsequence lengths over every pair of prefixes."""
    rows = [[0] * (len(right) + 1)]
    for token in left:
        row = [0]
        for j, other in enumerate(right):
            row.append(rows[-1][j] + 1 if token == other else max(rows[-1][j + 1], row[-1]))
        rows.append(row)
    return rows


def _position_states(reference, observed):
    """Classify positions over all maximum ordered word alignments.

    A word excluded by order could still occur elsewhere in the draft.
    Repeated words must never be assigned to an arbitrary endpoint.
    """
    n, m = len(reference), len(observed)
    prefix = _ordered_prefix(reference, observed)
    suffix = _ordered_prefix(reference[::-1], observed[::-1])
    optimum = prefix[n][m]
    states = []
    for i, token in enumerate(reference):
        absent_possible = any(prefix[i][j] + suffix[n - i - 1][m - j] == optimum
                              for j in range(m + 1))
        present_possible = any(token == other and
                               prefix[i][j] + 1 + suffix[n - i - 1][m - j - 1] == optimum
                               for j, other in enumerate(observed))
        if present_possible:
            state = 'ambiguous' if absent_possible else 'matched'
        else:
            state = 'out-of-order' if token in observed else 'absent'
        states.append(state)
    return states


def english_steps(reference_normalized, first_normalized, last_normalized, raw_normalized):
    """Diagnose already normalized strings without changing the phase-one score.

    First and last refer only to recorded preview snapshots. The locations
    describe reference English words, not audio times, phonemes or clipping.
    """
    ref, first, last, final = map(_tokens, (reference_normalized, first_normalized,
                                            last_normalized, raw_normalized))
    target = Counter(ref)
    before, after = (target & Counter(words) for words in (last, final))
    snapshots = (first, last, final)
    aligned = [_position_states(ref, words) for words in snapshots]
    positions = []
    for i, word in enumerate(ref):
        where = ('only' if len(ref) == 1 else 'first' if not i else
                 'last' if i == len(ref) - 1 else 'internal')
        positions.append({'token': word, 'where': where, 'first': aligned[0][i],
                          'last': aligned[1][i], 'final': aligned[2][i]})
    return {'target': len(ref), 'last': sum(before.values()), 'matched': sum(after.values()),
            'added': list((after - before).elements()), 'lost': list((before - after).elements()),
            'sameLetterStream': ''.join(ref) == ''.join(final), 'positions': positions}
