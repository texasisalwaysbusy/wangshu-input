"""Synthetic bundle contract, plus explicit stale and mismatched controls.
No dependencies, disk writes, installed packages, or processes required.
"""
import copy
import hashlib
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import verify_windows_voice_bundle as bundle


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


class MemoryFile:
    def __init__(self, value):
        self.value = value

    def open(self, mode):
        assert mode == 'rb'
        return io.BytesIO(self.value)

    def stat(self):
        return SimpleNamespace(st_size=len(self.value))


def header(arch, dll, marker):
    # PE headers only. No executable payload or code section.
    raw = bytearray(400)
    raw[:2] = b'MZ'
    struct.pack_into('<I', raw, 60, 64)
    raw[64:68] = b'PE\x00\x00'
    x64 = arch == 'x64'
    struct.pack_into('<HH', raw, 68, 0x8664 if x64 else 0x14c, 1)
    struct.pack_into('<HHH', raw, 84, 128, 0x2002 if dll else 2, 0x20b if x64 else 0x10b)
    return bytes(raw) + marker.encode()


class PublishedArchives(unittest.TestCase):
    def test_published_lock_pair(self):
        source = bundle.PROJECT / 'docs/speech-dependencies.json'
        expected = '7b8a4219e5cf5544162a3ec2bea7f37d085ea84881cc3154e27a5880791573e4'
        self.assertEqual(bundle.digest(source), expected)
        deps = bundle.windows_dependencies(expected)
        self.assertNotIn('sherpa-windows-asr-x86', bundle.read_json(source))
        sizes = {'x64': 22926419, 'x86': 19475695}
        for arch, suffix in [('x64', ''), ('x86', '-x86')]:
            entry = deps['sherpa-windows-asr' + suffix]
            self.assertEqual(entry['bytes'], sizes[arch])
            self.assertIn('-win-' + arch + '-shared-MT-Release-no-tts.', entry['archive'])
            self.assertTrue(entry['url'].endswith('/v1.13.6/' + entry['archive']))
        self.assertNotEqual(deps['sherpa-windows-asr']['sha256'],
                            deps['sherpa-windows-asr-x86']['sha256'])
        with self.assertRaises(ValueError):
            bundle.windows_dependencies('0' * 64)

    def test_reject_mismatched_or_shadowed_source(self):
        for delta in [{'schema_version': True}, {'version': 'other'},
                      {'dependencies_sha256': '0' * 64}, {}]:
            common = {'version': 'one'}
            if not delta:
                common['sherpa-windows-asr-x86'] = {}
            extra = dict(schema_version=1, dependencies_sha256='1' * 64, version='one')
            extra.update(delta)
            with patch.object(bundle, 'checked_manifest', side_effect=[common, extra]):
                with self.assertRaises(ValueError):
                    bundle.windows_dependencies('1' * 64)


class BundleContract(unittest.TestCase):
    def setUp(self):
        inputs = {'windows/voice_helper.cpp': sha(b'helper'), 'data/pinyin.tsv': sha(b'table')}
        deps = {'version': 'fixture', 'sherpa-windows-asr': {'sha256': sha(b'runtime64')},
                'sherpa-windows-asr-x86': {'sha256': sha(b'runtime32')}}
        self.files = {k: MemoryFile(header(a, dll, k)) for k, (a, dll) in bundle.ARCHITECTURES.items()}
        primary = dict(schema_version=2, tests_build=False, build_scope='production', exit_code=0,
                       source_stable=True, compilers_stable=True, changed_during_build=[],
                       compilers_changed=[], inputs_sha256=inputs.copy(),
                       outputs={k:sha(v.value) for k,v in self.files.items()})
        helper = copy.deepcopy(primary)
        helper.update(build_scope='voice-helper-only',
                      outputs={bundle.HELPER:sha(header('x86', False, bundle.HELPER))})
        self.files['data/pinyin.tsv'] = MemoryFile(b'table')
        base = {k:sha(v.value) for k,v in self.files.items()}
        selected = {k:{'sha256':sha(k.encode())} for k in bundle.MODELS}
        for arch, prefix in bundle.ROOTS.items():
            for name in bundle.LIBRARIES | {bundle.HELPER}:
                self.files[prefix + name] = MemoryFile(header(arch, name!=bundle.HELPER, name))
            for name in bundle.MODELS | {'NOTICE.txt'}:
                self.files[prefix+'models/'+name] = MemoryFile(name.encode())
        supplied = {k:sha(v.value) for k,v in self.files.items() if k not in base}
        lock = dict(schema_version=1, kind='wangshu-windows-dual-voice', version='fixture',
                    archives={'x64':sha(b'runtime64'),'x86':sha(b'runtime32')}, members_sha256=supplied)
        self.row = dict(base=base, primary=primary, helper=helper, lock=lock, inputs=inputs,
                        dependencies=deps, models=dict(selected_files=selected))

    def verify(self):
        manifest, pe = bundle.expected_files(**self.row)
        bundle.verify_files(self.files, manifest, pe)

    def test_consistent(self):
        self.verify()

    def test_optional_provider(self):
        name = 'voice/voice-x86/' + bundle.PROVIDER
        self.files[name] = MemoryFile(header('x86', True, 'optional'))
        self.row['lock']['members_sha256'][name] = sha(self.files[name].value)
        self.verify()

    def test_refuse(self):
        for label, change in (
            ('unapproved-x86', lambda r:r['dependencies'].pop('sherpa-windows-asr-x86')),
            ('runtime-version', lambda r:r['lock'].update(version='old')),
            ('wrong-archive', lambda r:r['lock']['archives'].update(x64=sha(b'runtime32'))),
            ('scope', lambda r:r['helper'].update(build_scope='production')),
            ('unstable', lambda r:r['primary'].update(source_stable=False)),
            ('wrong-source', lambda r:r['helper']['inputs_sha256'].update({'windows/voice_helper.cpp':sha(b'old')})),
            ('extra-input', lambda r:r['primary']['inputs_sha256'].update(old='a'*64)),
            ('stale-dll', lambda r:r['primary']['outputs'].update({'wangshu-ime-x64.dll':'0'*64})),
            ('old-x86', lambda r:r['helper']['outputs'].update({bundle.HELPER:'1'*64})),
            ('old-x64', lambda r:r['lock']['members_sha256'].update({'voice/'+bundle.HELPER:'2'*64})),
            ('model', lambda r:r['lock']['members_sha256'].update({'voice/models/encoder.onnx':'3'*64})),
            ('wrong-table', lambda r:r['base'].update({'data/pinyin.tsv':'4'*64})),
            ('notice', lambda r:r['lock']['members_sha256'].pop('voice/models/NOTICE.txt')),
            ('mismatch', lambda r:r['lock']['members_sha256'].update({'voice/models/NOTICE.txt':'5'*64})),
            ('extra', lambda r:r['lock']['members_sha256'].update({'voice/unexpected':'a'*64})),
            ('overlap', lambda r:r['base'].update({'Voice/old':'b'*64})),
        ):
            row = copy.deepcopy(self.row)
            change(row)
            with self.subTest(case=label), self.assertRaises(ValueError):
                bundle.expected_files(**row)

    def test_assembled(self):
        hashes, pe = bundle.expected_files(**self.row)
        path = 'voice/voice-x86/onnxruntime.dll'
        for label in ('missing','extra','corrupt','wrong-arch','wrong-kind','truncated'):
            files = self.files.copy()
            expected = hashes.copy()
            if label == 'missing':
                del files[path]
            elif label == 'extra':
                files['stray'] = MemoryFile(b'unknown')
            elif label == 'corrupt':
                files[path] = MemoryFile(b'changed')
            else:
                raw = header('x64' if label == 'wrong-arch' else 'x86', label != 'wrong-kind', 'bad')
                files[path] = MemoryFile(raw[:28] if label == 'truncated' else raw)
                expected[path] = sha(files[path].value)
            with self.subTest(case=label), self.assertRaises(ValueError):
                bundle.verify_files(files, expected, pe)


if __name__ == '__main__':
    unittest.main()
