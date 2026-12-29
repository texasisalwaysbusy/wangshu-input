"""Static and in-memory tests only. Run python -I -B tests/voice_profiles_test.py."""
import contextlib
import copy
import importlib.util
import io
import json
from pathlib import Path
import unittest
import warnings
import zipfile


PROJECT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('profiles', PROJECT / 'tools/check_voice_profiles.py')
profiles = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(profiles)


def record(data):
    return {'bytes': len(data), 'sha256': profiles.sha(data)}


DATA = [(name, ('synthetic ' + name).encode()) for name in (*profiles.FILES, 'NOTICE.txt')]


def fixture(entries=DATA, method=zipfile.ZIP_STORED):
    """Synthetic ZIP with its own outer identity but a fixed member allowlist."""
    data = io.BytesIO()
    with warnings.catch_warnings(), zipfile.ZipFile(data, 'w', compression=method) as bundle:
        warnings.simplefilter('ignore', UserWarning)
        for name, value in entries:
            bundle.writestr(name, value)
    pack = record(data.getvalue())
    pack['notice'] = record(DATA[-1][1])
    return data, {'package': pack, 'selected_files': {k: record(v) for k, v in DATA[:-1]}}


def read(name):
    return profiles.text_bytes(name).decode('utf-8')


class StaticProfiles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = profiles.check_static()

    def test_two_profiles_and_default(self):
        self.assertEqual(list(self.manifest['profiles']), ['production', 'xasr-dev'])
        self.assertEqual(self.manifest['default'], 'production')
        for key, usage, kind, tail, size in (
                ('production', 'production', 'zipformer', 8000, 199056205),
                ('xasr-dev', 'development-only', 'zipformer2', 30720, 169227953)):
            profile = self.manifest['profiles'][key]
            self.assertEqual((profile['usage'], profile['model_type'], profile['tail_samples_16k']),
                             (usage, kind, tail))
            self.assertEqual(tuple(profile['selected_files']), profiles.FILES)
            self.assertEqual(sum(item['bytes'] for item in profile['selected_files'].values()), size)

    def test_manifest_and_default_are_pinned(self):
        raw = profiles.text_bytes('docs/voice-profiles.json')
        for old, new in [(b'"default": "production"', b'"default": "xasr-dev"'),
                         (b'"development-only"', b'"production"'), (b'30720', b'8000'),
                         (b'"cpu"', b'"gpu"'), (b'"max_active_paths": 4', b'"max_active_paths": 1')]:
            self.assertIn(old, raw)
            with self.subTest(new=new), self.assertRaises(ValueError):
                profiles.pinned_json(raw.replace(old, new), profiles.MANIFEST_LF_SHA256)

    def test_notice_regenerated_and_development_marker_required(self):
        profile = self.manifest['profiles']['xasr-dev']
        notice = profiles.notice(profile, profiles.text_bytes('third_party/sherpa/LICENSE'))
        self.assertIn(b'Development testing only.', notice)
        self.assertIn(profile['source']['model_card'].encode(), notice)
        self.assertIn(profile['source']['url'].encode(), notice)
        changed = copy.deepcopy(self.manifest)
        changed['profiles']['xasr-dev']['source']['url'] += '.wrong'
        with self.assertRaisesRegex(ValueError, 'NOTICE'):
            profiles.check_records(changed)

    def test_product_and_probe_dependency_locks(self):
        declared = self.manifest['runtimes']
        self.assertEqual(declared['product']['sherpa_onnx'], '1.13.6')
        self.assertEqual(declared['windows_x64_probe']['sherpa_onnx'], '1.13.4')
        changed = copy.deepcopy(self.manifest)
        changed['runtimes']['product']['dependency_locks']['docs/windows-speech-x86.json'] = '0' * 64
        with self.assertRaises(ValueError):
            profiles.check_records(changed)

    def test_probe_runtime_architecture_binding(self):
        source = read(profiles.PROBE)
        runtime = self.manifest['runtimes']
        for target, other in [('x64', 'x86'), ('x86', 'x64')]:
            item = runtime['windows_' + target + '_probe']
            self.assertEqual((item['sherpa_onnx'], item['onnxruntime']), ('1.13.4', '1.27.0'))
            for name, meta in item['files'].items():
                foreign = runtime['windows_' + other + '_probe']['files'][name]
                self.assertNotEqual(meta['sha256'], foreign['sha256'])
                changed = source.replace(meta['sha256'], foreign['sha256'])
                with self.subTest(target=target, name=name), self.assertRaises(ValueError):
                    profiles.check_probe_runtimes(runtime, profiles.compact(changed))
        for old, new in [
                ('#elif defined(__i386__)', '#elif defined(__x86_64__)'),
                ('sizeof(void*) == 8', 'sizeof(void*) == 4'),
                ('architecture[] = "x86"', 'architecture[] = "x64"'),
                ('verify(ort, ortHash);', 'verify(ort, sherpaHash);'),
                ('verify(sherpa, sherpaHash);', ''),
                ('LOAD3', 'LOAD2'), ('<< architecture', '<< profile.label')]:
            self.assertIn(old, source)
            changed = source.replace(old, new) + '\n// ' + old + '\n'
            with self.subTest(old=old), self.assertRaises(ValueError):
                profiles.check_probe_runtimes(runtime, profiles.compact(changed))

    def test_android_and_windows_source_drift(self):
        for name, old, new in [
                (profiles.JAVA + 'VoiceModels.java', '181895032L', '181895033L'),
                (profiles.JAVA + 'OfflineVoice.java', 'tailSamples(16000)', 'tailSamples(8000)'),
                (profiles.JAVA + 'OfflineVoice.java', 'getMinBufferSize(16000', 'getMinBufferSize(8000'),
                (profiles.JAVA + 'OfflineVoice.java', 'VOICE_RECOGNITION,16000', 'VOICE_RECOGNITION,48000'),
                (profiles.JAVA + 'OfflineVoice.java', 'AudioFormat.CHANNEL_IN_MONO', 'AudioFormat.CHANNEL_IN_STEREO'),
                (profiles.JAVA + 'OfflineVoice.java', 'AudioFormat.ENCODING_PCM_16BIT', 'AudioFormat.ENCODING_PCM_FLOAT'),
                (profiles.JAVA + 'OfflineVoice.java', 'new short[1600]', 'new short[800]'),
                (profiles.JAVA + 'OfflineVoice.java', 'acceptWaveform(samples,16000)', 'acceptWaveform(samples,8000)'),
                (profiles.JAVA + 'OfflineVoice.java', 'audio.validate();', ''),
                (profiles.JAVA + 'OfflineVoice.java', 'features.getSampleRate()!=16000', 'features.getSampleRate()!=8000'),
                (profiles.JAVA + 'OfflineVoice.java', 'features.getFeatureDim()!=80', 'features.getFeatureDim()!=40'),
                (profiles.JAVA + 'OfflineVoice.java', 'features.getDither()!=0', 'features.getDither()!=1'),
                (profiles.JAVA + 'OfflineVoice.java', 'audio.getSampleRate()!=16000', 'audio.getSampleRate()!=48000'),
                (profiles.JAVA + 'OfflineVoice.java', 'audio.getChannelCount()!=1', 'audio.getChannelCount()!=2'),
                (profiles.JAVA + 'OfflineVoice.java', 'audio.getAudioFormat()!=', 'audio.getAudioFormat()=='),
                (profiles.REPLAY, '"zipformer2"', '"zipformer"'),
                (profiles.REPLAY, 'setMaxActivePaths(4)', 'setMaxActivePaths(1)'),
                (profiles.PROBE, '30720', '8000'),
                (profiles.PROBE, 'profile.hashes[i]', 'profile.hashes[0]'),
                ('windows/voice_helper.cpp', 'sampleRate/2', 'sampleRate/4'),
                ('windows/voice_helper.cpp', 'modified_beam_search', 'greedy_search')]:
            original = read(name)
            self.assertIn(old, original)
            # An old declaration in a comment cannot satisfy the live contract.
            changed = original.replace(old, new) + '\n// ' + old + '\n'
            with self.subTest(name=name, old=old), self.assertRaises(ValueError):
                profiles.check_sources(self.manifest, lambda key: changed if key == name else read(key))

    def test_lab_profile_cannot_be_selected_or_redirected_implicitly(self):
        for name, old, new in [
                ('android/app/build.gradle', "projectProperties['wangshuDevXasr']", "projectProperties['other']"),
                ('android/app/build.gradle', "'.xasrlab'", "'.xasrdev'"),
                ('android/app/build.gradle', "variant.name != 'fullDebug'", 'false'),
                (profiles.JAVA + 'VoiceModels.java', '169240342L', '169240343L'),
                (profiles.JAVA + 'VoiceModels.java', 'source.finish(buffer);', ''),
                (profiles.JAVA + 'VoiceModels.java', '11877L', '11878L'),
                (profiles.JAVA + 'OfflineVoice.java', 'rate * 1920', 'rate * 1000'),
                (profiles.JAVA + 'SettingsActivity.java', '!BuildConfig.DEV_XASR&&', ''),
                (profiles.JAVA + 'SettingsActivity.java', 'VoiceModels.install(',
                 'OfflineVoice.prepare(getApplicationContext()); VoiceModels.install('),
                (profiles.JAVA + 'VoiceModels.java', 'source.finish(buffer);',
                 'source.finish(buffer); new OnlineRecognizer(null, config);'),
                ('android/app/src/androidTest/java/org/wangshu/ime/ImeInstrumentation.java',
                 'BuildConfig.DEV_XASR || replayRequested', 'replayRequested')]:
            original = read(name)
            self.assertIn(old, original)
            changed = original.replace(old, new)
            with self.subTest(name=name, old=old), self.assertRaises(ValueError):
                profiles.check_sources(self.manifest, lambda key: changed if key == name else read(key))

    def test_no_unpaired_package_argument(self):
        for args in (['--profile', 'xasr-dev'], ['--package', 'unused.zip'], ['--profile', 'unapproved']):
            with self.subTest(args=args), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                profiles.main(args)

    def test_static_summary_does_not_assume_runtime_or_package(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(profiles.main([]), 0)
        result = json.loads(output.getvalue())
        self.assertEqual((result['source'], result['runtime'], result['package']), ('PASS', 'NOT_RUN', 'NOT_RUN'))


class ArchiveChecks(unittest.TestCase):
    def test_streams_both_compressions(self):
        for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            stream, profile = fixture(method=method)
            with self.subTest(method=method):
                self.assertEqual(profiles.verify_bytes(stream, profile)['members'], 5)

    def test_bad_member_identity_even_if_outer_bytes_match(self):
        for name, content in DATA:
            altered = [(k, b'?' * len(v) if k == name else v) for k, v in DATA]
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'member SHA-256'):
                profiles.verify_bytes(*fixture(altered))

    def test_missing_unknown_duplicate_ambiguous_or_reordered(self):
        cases = [DATA[:-1], DATA + [DATA[0]], DATA + [('other', b'x')], list(reversed(DATA)),
                 DATA[:-1] + [('NOTICE.TXT', DATA[-1][1])],
                 [('../encoder.onnx', DATA[0][1])] + DATA[1:]]
        for index, entries in enumerate(cases):
            with self.subTest(case=index), self.assertRaisesRegex(ValueError, 'exactly one NOTICE'):
                profiles.verify_bytes(*fixture(entries))

    def test_truncation_trailing_bytes_and_wrong_zip(self):
        stream, profile = fixture()
        data = stream.getvalue()
        for damaged in (data[:-1], data + b'0', b'X' + data[1:]):
            with self.subTest(length=len(damaged)), self.assertRaises(ValueError):
                profiles.verify_bytes(io.BytesIO(damaged), profile)


if __name__ == '__main__':
    unittest.main()
