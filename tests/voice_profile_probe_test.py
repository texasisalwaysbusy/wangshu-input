"""Development-only paired speech probe protocol and refusal checks.

Run python -I -B tests/voice_profile_probe_test.py [path/to/speech_profile_probe.exe].
No model, sound card, test corpus or installation is required for these checks.
For a single explicit developer replay call:
  python tests/voice_profile_probe_test.py --replay EXE production android-stream
      silence-1s DLL_DIR ENCODER DECODER JOINER TOKENS
Replace silence-1s with an approved fixture and add --wav FILE when applicable.
Supply --expect-arch x86 or --expect-arch x64 to require a matching tagged receipt.
The binary rechecks the six PCM identities and all model/runtime hashes.
Supply only trusted locally built tools and approved, non-personal test WAVs.
No reference transcript, audio, model, app directory or deployment is bundled.
"""
import argparse
import hashlib
import json
import io
import math
from pathlib import Path
import struct
import subprocess
import sys
import unittest
import wave


FLOWS = ('raw', 'guarded', 'windows-file', 'android-file', 'android-stream')
# Same fixture labels and unmodified samples as the Full-only test entry.
# The final two fixtures are synthetic pulse/tone negatives, not speech.
INPUTS = {
    'public-zh': (95040, '2cd864d270767bbae9142c8199a5024f4ad934ece7bb01cb9a7bf6fc834cdd31'),
    'public-en': (53120, '250ad0cb6db118eae8fb8c17f9a1ec29e4b4c86dae5502729626a55ff57fccf1'),
    'public-mixed': (132160, 'eac8e3e75290c922ee389fdcc525ebb842bd47537ddd5b4e637e9d27fd585da6'),
    'silence-1s': (16000, '0c92bddb4e96f3ea9ec9f0f64a668255a6c15527ac09f6f119cafde60c7c4a39'),
    'synthetic-pulse': (80000, '8dbf191f6bbad172ee28fbb1828a87d51a2f563330e1791907b8f3a30e3ecadf'),
    'synthetic-tone': (64000, 'a1524e94b68f8320587eec2389bdb9e01347d312b3b5906e8f071e9b93b6c245'),
}


def framed(approved):
    """Pack already approved, exact 16 kHz mono PCM16 WAVs in the supplied order."""
    if not 1 <= len(approved) <= 2048:
        raise ValueError('bad row count')
    packet = bytearray(b'WS16' + struct.pack('<I', len(approved)))
    for source, expected in approved:
        with wave.open(str(source) if isinstance(source, Path) else source, 'rb') as audio:
            size = audio.getnframes()
            if ((audio.getframerate(), audio.getsampwidth(), audio.getnchannels(),
                 audio.getcomptype()) != (16000, 2, 1, 'NONE') or not 1 <= size <= 512000):
                raise ValueError('expected mono PCM16 16 kHz, 1 sample to 32 seconds')
            pcm = audio.readframes(size)
            if len(pcm) != 2 * size or hashlib.sha256(pcm).hexdigest() != expected:
                raise ValueError('unexpected PCM')
        packet.extend(struct.pack('<I', size))
        packet.extend(pcm)
    return packet


def one_fixture(label, wav=None):
    frames, digest = INPUTS[label]
    if label == 'silence-1s':
        if wav is not None:
            raise ValueError('silence is generated without a file')
        sample = bytes(2 * frames)
        if hashlib.sha256(sample).hexdigest() != digest:
            raise ValueError('silence identity')
        return b'WS16' + struct.pack('<II', 1, frames) + sample
    if wav is None:
        raise ValueError('expected pinned public or synthetic WAV')
    return framed([(wav, digest)])


def receipt(data, profile, flow, frames, fixture=None, *, expect_arch=None):
    """Parse only after a successful exit. All timings are elapsed milliseconds."""
    expected = {'production': ('zipformer', '8000'), 'xasr-dev': ('zipformer2', '30720')}
    lines = data.decode('ascii').splitlines()
    if profile not in expected or flow not in FLOWS or not frames or len(lines) != len(frames) + 2:
        raise ValueError('incomplete receipt')
    head = lines[0].split('\t')
    tag = head[0]
    single = tag in ('LOAD2', 'LOAD3')
    architecture = None
    if tag == 'LOAD3':
        if len(head) != 9 or head[8] not in ('x86', 'x64'):
            raise ValueError('invalid probe architecture')
        architecture = head.pop()
    if expect_arch is not None and architecture != expect_arch:
        raise ValueError('probe architecture mismatch')
    if single:
        if fixture not in INPUTS or len(head) != 8 or (frames, head[7]) != ([INPUTS[fixture][0]], INPUTS[fixture][1]):
            raise ValueError('fixture identity mismatch')
    elif flow not in ('raw', 'guarded') or fixture is not None:
        raise ValueError('legacy receipts lack application paths and input identity')
    if len(head) != (8 if single else 7) or head[:6] != [tag if single else 'LOAD', profile, flow, *expected[profile], '1.13.4']:
        raise ValueError('unexpected loaded profile')
    marker, peak = lines[-1].split('\t')
    if marker != 'PEAK' or int(peak) <= 0 or not math.isfinite(float(head[6])) or float(head[6]) < 0:
        raise ValueError('missing load or peak data')
    rows = []
    for index, line in enumerate(lines[1:-1]):
        fields = line.split('\t')
        if len(fields) != (21 if single else 16) or fields[0] != 'ROW':
            raise ValueError('bad row')
        ordinal, n, start, end, veto, restarts, hidden, edits, first = map(int, fields[1:10])
        first_ms, stop_ms, total_ms = map(float, fields[10:13])
        first_text, last, raw = [bytes.fromhex(x).decode('utf-8') for x in fields[13:16]]
        if (ordinal != index or n != frames[index] or not 0 <= start <= n or not 0 <= end <= n
                or veto not in (0, 1) or (veto and raw) or (not veto and end <= start)
                or min(restarts, hidden, edits) < 0 or not all(map(math.isfinite, (first_ms, stop_ms, total_ms)))
                or not 0 <= stop_ms <= total_ms or (flow in ('raw', 'windows-file', 'android-file') and (veto or start or end != n or restarts or hidden))
                or (first == -1 and (first_ms != -1 or first_text or last or edits))
                or (first != -1 and (not 1 <= first <= n or not first_text or not edits or not 0 <= first_ms <= total_ms))):
            raise ValueError('inconsistent row')
        rows.append(dict(frames=n, start=start, end=end, veto=bool(veto), restarts=restarts,
                         hiddenBlocks=hidden, changes=edits, firstFrame=first,
                         firstElapsedMs=first_ms, finishMs=stop_ms, elapsedMs=total_ms,
                         first=first_text, last=last, raw=raw))
        if single:
            before_pad, after_pad, after_finish, padding = map(int, fields[17:])
            if (min(before_pad, after_pad, after_finish) < 0 or padding != (0 if veto else int(head[4]))
                    or (flow.endswith('-file') and first != -1)
                    or (flow == 'android-file' and before_pad)
                    or (flow.startswith('android-') and after_pad)
                    or (veto and (after_pad or after_finish or fields[16]))):
                raise ValueError('inconsistent phase receipt')
            rows[-1].update(windowsNumbers=bytes.fromhex(fields[16]).decode('utf-8'),
                            beforePaddingSteps=before_pad, afterPaddingSteps=after_pad,
                            afterFinishSteps=after_finish, submittedTail=padding)
    result = dict(profile=profile, flow=flow, modelType=head[3], tail=int(head[4]), fixture=fixture,
                  sherpa=head[5], modelLoadMs=float(head[6]), peakWorkingSetBytes=int(peak), rows=rows)
    if architecture is not None:
        result['architecture'] = architecture
    if single:
        # The fixture digest has already been checked against the binary's
        # receipt. Legacy multi-row receipts do not carry such an identity.
        row = rows[0]
        negative = fixture in ('silence-1s', 'synthetic-pulse', 'synthetic-tone')
        failed = (row['firstFrame'] != -1 or bool(row['raw'])) if negative else not row['raw'].strip()
        result.update(pcmSha256=head[7], screen='negative-empty' if negative else 'speech-present',
                      status='FAIL' if failed else 'PASS', accuracy='NOT_RUN')
    return result


class Protocol(unittest.TestCase):
    def test_wav_and_order(self):
        def make(rate=16000, channels=1):
            stream = io.BytesIO()
            with wave.open(stream, 'wb') as audio:
                audio.setparams((channels, 2, rate, 0, 'NONE', ''))
                audio.writeframes(b'\0\x80\xff\x7f')
            stream.seek(0)
            return stream
        digest = hashlib.sha256(b'\0\x80\xff\x7f').hexdigest()
        self.assertEqual(framed([(make(), digest)]),
                         b'WS16' + struct.pack('<IIhh', 1, 2, -32768, 32767))
        for stream, key in [(make(), 'wrong'), (make(8000), digest), (make(channels=2), digest)]:
            with self.assertRaises(ValueError):
                framed([(stream, key)])
        with self.assertRaises(ValueError):
            framed([])

    def test_receipt_rejects_substitution_truncation_and_bad_ranges(self):
        sample = (b'LOAD\tproduction\tguarded\tzipformer\t8000\t1.13.4\t200\n'
                  b'ROW\t0\t2000\t0\t2000\t0\t0\t0\t1\t1600\t15\t13\t30\t41\t41\t410942\n'
                  b'PEAK\t50000\n')
        self.assertEqual(receipt(sample, 'production', 'guarded', [2000])['rows'][0]['raw'], 'A\tB')
        for invalid in [sample[:-12], sample.replace(b'production', b'xasr-dev'),
                        sample.replace(b'8000', b'30720'), sample.replace(b'\t15\t', b'\tnan\t'),
                        sample.replace(b'\t1600\t', b'\t2001\t'),
                        sample.replace(b'ROW\t0', b'ROW\t1'), sample.replace(b'guarded', b'raw')]:
            with self.assertRaises(ValueError):
                receipt(invalid, 'production', 'guarded', [2000])

    def test_v2_binds_sample_and_decode_order(self):
        digest = INPUTS['silence-1s'][1].encode()
        sample = (b'LOAD2\tproduction\tandroid-file\tzipformer\t8000\t1.13.4\t200\t' + digest + b'\n'
                  b'ROW\t0\t16000\t0\t16000\t0\t0\t0\t0\t-1\t-1\t13\t30\t\t\t\t\t0\t0\t4\t8000\n'
                  b'PEAK\t50000\n')
        def parse(value):
            return receipt(value, 'production', 'android-file', [16000], 'silence-1s')
        self.assertEqual(parse(sample)['rows'][0]['submittedTail'], 8000)
        for invalid in [sample.replace(digest, b'0' * 64), sample.replace(b'\t0\t0\t4\t8000', b'\t1\t0\t3\t8000'),
                        sample.replace(b'\t0\t0\t4\t8000', b'\t0\t1\t3\t8000'),
                        sample.replace(b'\t4\t8000', b'\t4\t30720')]:
            with self.assertRaises(ValueError):
                parse(invalid)
        with self.assertRaises(ValueError):
            one_fixture('silence-1s', io.BytesIO())
        with self.assertRaises(ValueError):
            one_fixture('public-en')

    def test_v3_requires_the_declared_probe_architecture(self):
        digest = INPUTS['silence-1s'][1].encode()
        prefix = b'LOAD3\tproduction\tguarded\tzipformer\t8000\t1.13.4\t200\t' + digest
        rows = (b'\nROW\t0\t16000\t0\t16000\t0\t0\t0\t0\t-1\t-1\t13\t30\t\t\t\t\t0\t4\t0\t8000\n'
                b'PEAK\t50000\n')

        def parse(header, arch):
            return receipt(header + rows, 'production', 'guarded', [16000], 'silence-1s',
                           expect_arch=arch)

        for arch, other in (('x86', 'x64'), ('x64', 'x86')):
            head = prefix + b'\t' + arch.encode()
            self.assertEqual(parse(head, arch)['architecture'], arch)
            with self.assertRaises(ValueError):
                parse(head, other)
        for suffix in (b'', b'\t', b'\tarm64', b'\tx86\tx64'):
            with self.assertRaises(ValueError):
                parse(prefix + suffix, None)
        legacy = prefix.replace(b'LOAD3', b'LOAD2')
        self.assertNotIn('architecture', parse(legacy, None))
        with self.assertRaises(ValueError):
            parse(legacy, 'x64')

    def test_executable_rejects_unknown_profile_and_invalid_inputs(self):
        if not executable:
            self.skipTest('no probe supplied')
        legal = one_fixture('silence-1s')
        wrong_file = Path(__file__).resolve()
        cases = [('auto', 'raw', legal, 'unknown profile'),
                 ('production', 'auto', legal, 'unknown flow'),
                 ('production', 'raw', b'bad!', 'incorrect PCM format'),
                 ('xasr-dev', 'guarded', b'WS16', 'truncated PCM input'),
                 ('production', 'guarded', b'WS16' + struct.pack('<I', 0), 'out-of-range PCM count'),
                 ('production', 'android-file', legal[:4] + struct.pack('<I', 2), 'out-of-range PCM count'),
                 ('production', 'android-stream', legal[:-1] + b'1', 'unapproved PCM'),
                 ('xasr-dev', 'windows-file', legal + b'1', 'unexpected PCM trailer'),
                 ('production', 'raw', legal, 'profile SHA-256 mismatch'),
                 ('xasr-dev', 'guarded', legal, 'profile SHA-256 mismatch')]
        for profile, flow, pcm, message in cases:
            with self.subTest(profile=profile, flow=flow, message=message):
                result = subprocess.run([executable, profile, flow, wrong_file.parent, *([wrong_file] * 4)],
                                        input=pcm, capture_output=True, timeout=10)
                self.assertEqual(result.returncode, 1)
                self.assertEqual(result.stdout, b'')
                self.assertEqual(result.stderr.decode().strip(), 'ERROR ' + message)

    def test_fixture_screen_never_replaces_raw_or_scores(self):
        def parse(label, raw, preview=''):
            n, digest = INPUTS[label]
            row = ['ROW', 0, n, 0, n, 0, 0, 0, int(bool(preview)),
                   1600 if preview else -1, 9 if preview else -1, 1, 12,
                   preview.encode().hex(), '', raw.encode().hex(), '', 1, 0, 2, 8000]
            data = (f'LOAD2\tproduction\tandroid-stream\tzipformer\t8000\t1.13.4\t10\t{digest}\n'
                    + '\t'.join(map(str, row)) + '\nPEAK\t1000\n')
            result = receipt(data.encode('ascii'), 'production', 'android-stream', [n], label)
            self.assertEqual(result['pcmSha256'], digest)
            self.assertEqual(result['accuracy'], 'NOT_RUN')
            self.assertEqual(result['rows'][0]['raw'], raw)
            self.assertEqual(result['rows'][0]['first'], preview)
            return result

        for label in ('silence-1s', 'synthetic-tone', 'synthetic-pulse'):
            self.assertEqual(parse(label, '')['screen'], 'negative-empty')
            self.assertEqual(parse(label, '')['status'], 'PASS')
            for raw, preview in (('A', ''), ('', 'A'), (' ', '')):
                self.assertEqual(parse(label, raw, preview)['status'], 'FAIL')
        for label in ('public-zh', 'public-en', 'public-mixed'):
            self.assertEqual(parse(label, 'x')['screen'], 'speech-present')
            self.assertEqual(parse(label, 'x')['status'], 'PASS')
            for raw in ('', ' ', '\u3000', '\u00a0', '\x85'):
                self.assertEqual(parse(label, raw, 'partial')['status'], 'FAIL')


def replay_cli(argv):
    cli = argparse.ArgumentParser(description='One approved sample; the output is file replay only.')
    cli.add_argument('probe', type=Path)
    cli.add_argument('profile', choices=('production', 'xasr-dev'))
    cli.add_argument('flow', choices=FLOWS)
    cli.add_argument('fixture', choices=INPUTS)
    cli.add_argument('runtime', type=Path)
    cli.add_argument('models', type=Path, nargs=4, metavar='FILE')
    cli.add_argument('--wav', type=Path)
    cli.add_argument('--expect-arch', choices=('x86', 'x64'))
    args = cli.parse_args(argv)
    packet = one_fixture(args.fixture, args.wav)
    paths = [p.resolve(strict=True) for p in (args.runtime, *args.models)]
    observed = subprocess.run([args.probe.resolve(strict=True), args.profile, args.flow, *paths],
                              input=packet, capture_output=True, timeout=120, check=True)
    result = receipt(observed.stdout, args.profile, args.flow, [INPUTS[args.fixture][0]], args.fixture,
                     expect_arch=args.expect_arch)
    print(json.dumps(result, ensure_ascii=True, allow_nan=False))
    return 1 if result['status'] == 'FAIL' else 0


executable = None
if __name__ == '__main__':
    if sys.argv[1:2] == ['--replay']:
        raise SystemExit(replay_cli(sys.argv[2:]))
    if len(sys.argv) == 2:
        executable = Path(sys.argv.pop()).resolve(strict=True)
    unittest.main(verbosity=2)
