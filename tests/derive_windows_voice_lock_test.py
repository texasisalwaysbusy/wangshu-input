"""Synthetic inert headers and tiny archives. Never run the generated fixtures.

Use a new scratch directory outside the checkout. Only the positive contract
and its read-only file controls need files. All malformed archives stay in RAM.
"""
import bz2
import contextlib
import copy
import io
import json
from pathlib import Path
import sys
import tarfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import derive_windows_voice_lock as tool
import verify_windows_voice_bundle as bundle
from windows_voice_bundle_test import header  # inert PE prefix with no code or payload

sha = tool.sha
MODELS = {name: ('inert-' + name).encode() for name in tool.MODELS}
MODEL = dict(source='fixture', model_card='synthetic',
             selected_files={k: dict(bytes=len(v), sha256=sha(v)) for k, v in MODELS.items()})
LICENSE = 'Synthetic license\n'
NOTICE = (b'Wangshu optional offline bilingual voice model\nApache-2.0\nSource: fixture\n'
          b'Model card: synthetic\n\nSynthetic license\n')
SEEDS = dict(MODELS, **{'NOTICE.txt': NOTICE})


def packed(members):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w', zipfile.ZIP_DEFLATED) as archive:
        for name, payload in members.items():
            archive.writestr(name, payload)
    return buffer.getvalue()


def root(architecture):
    return 'synthetic-win-' + architecture + '-shared'


def release(arch):
    return root(arch) + '.tar.bz2'


def libraries(arch, folder='lib', provider=False):
    names = tool.TARGETS if provider else tool.LIBRARIES
    return [(root(arch) + '/' + folder + '/' + n, header(arch, True, 'INERT-' + n)) for n in sorted(names)]


def tar(entries):
    output = io.BytesIO()
    with tarfile.open(fileobj=output, mode='w') as package:
        for name, raw in entries:
            info = tarfile.TarInfo(name)
            if type(raw) is int:
                info.type = bytes([raw])
                info.linkname = 'elsewhere' if info.type != tarfile.DIRTYPE else ''
                package.addfile(info)
            else:
                info.size = len(raw)
                package.addfile(info, io.BytesIO(raw))
    return bz2.compress(output.getvalue())


def parse(raw, arch='x64'):
    return tool.runtime_members(io.BytesIO(raw), dict(archive=release(arch)), arch)


class StreamControls(unittest.TestCase):
    def test_select_only_the_requested_members(self):
        for arch in ('x64', 'x86'):
            entries = [(root(arch), ord(tarfile.DIRTYPE)), (root(arch) + '/LICENSE', b'license')]
            entries += libraries(arch, 'bin', True)
            result = parse(tar(entries), arch)
            self.assertEqual(set(result), tool.TARGETS)
            for name, data in entries[2:]:
                self.assertEqual(result[name.split('/')[-1]], dict(member=name, bytes=len(data), sha256=sha(data)))

    def test_missing_conflicting_and_redirected_paths(self):
        entries = libraries('x64')
        dll, data = entries[0]
        for label, members in (
                ('missing', entries[:1]), ('duplicate', entries + [entries[0]]),
                ('second copy', entries + [(dll.replace('/lib/', '/bin/'), data)]),
                ('wrong folder', entries + [(dll.replace('/lib/', '/old/'), data)]),
                ('case', entries + [(dll.upper(), data)]),
                ('alias', entries + [(dll[:-3] + 'DLL', data)]),
                ('parent', entries + [(dll + '/other', data)]),
                ('sibling', entries + [(root('x64') + '/LIB/other', data)]),
                ('absolute', entries + [('/absolute', data)]),
                ('escape', entries + [(root('x64') + '/../file', data)]),
                ('windows device', entries + [(root('x64') + '/aux.txt', data)]),
                ('stream', entries + [(dll + ':alt', data)]),
                ('symlink', entries + [(root('x64') + '/optional', ord(tarfile.SYMTYPE))]),
                ('hardlink', entries + [(root('x64') + '/duplicate', ord(tarfile.LNKTYPE))])):
            with self.subTest(case=label), self.assertRaises(ValueError):
                parse(tar(members))

    def test_machine_kind_and_termination(self):
        first, other = libraries('x86')
        for raw in (header('x64', True, 'inert'), header('x86', False, 'inert'), b'MZ'):
            with self.assertRaises(ValueError):
                parse(tar([(first[0], raw), other]), 'x86')
        complete = tar(libraries('x64'))
        decoded = bz2.decompress(complete)
        for broken in (complete[:-5], complete + complete, complete + b'0',
                       bz2.compress(decoded + decoded), bz2.compress(decoded[:2048])):
            with self.assertRaises((OSError, ValueError, tarfile.TarError, EOFError)):
                parse(broken)

    def test_runtime_header_matches_normalized_declarations_only(self):
        member = root('x64') + '/' + tool.HEADER
        expected = sha(b'one\n two\n')

        def check(extra):
            proof = dict(normalized_sha256=expected)
            tool.runtime_members(io.BytesIO(tar(libraries('x64') + extra)),
                                 dict(archive=release('x64')), 'x64', proof)
            return proof

        raw = b'one  \r\n two\t\r\n'
        self.assertEqual(check([(member, raw)])['archive_member_sha256'], sha(raw))
        for extra in ([], [(member, b'one\ntwo\n')], [(member, b'one\n two\nx')],
                      [(member, b'one\n two')], [(member.upper(), raw)]):
            with self.assertRaises(ValueError):
                check(extra)

    def test_model_identity_and_notice(self):
        with patch.object(tool, 'NOTICE', (len(NOTICE), sha(NOTICE))):
            actual = tool.model_members(io.BytesIO(packed(SEEDS)), MODEL, LICENSE)
            self.assertEqual(actual, {k: sha(v) for k, v in SEEDS.items()})
            for fixture in [{k: v for k, v in SEEDS.items() if k != 'NOTICE.txt'},
                            {**SEEDS, 'NOTICE.txt': NOTICE[:-1] + b'!'},
                            {**SEEDS, 'Model/NOTICE.txt': NOTICE},
                            {**SEEDS, 'encoder.onnx': b'X' * len(SEEDS['encoder.onnx'])},
                            {**SEEDS, 'tokens.txt': b''}]:
                with self.assertRaises(ValueError):
                    tool.model_members(io.BytesIO(packed(fixture)), MODEL, LICENSE)
            with self.assertRaises(ValueError):
                tool.model_members(io.BytesIO(packed(SEEDS)), MODEL, 'Other license')


def encoded(obj):
    return json.dumps(obj, sort_keys=True).encode('utf-8')


def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('xb') as stream:
        stream.write(value if isinstance(value, bytes) else encoded(value))
    return path


def build(project, folder, outputs, primary=False):
    tools = {a: dict(path=str(project / ('inert-' + a)), sha256=sha(a.encode()))
             for a in (('x86', 'x64') if primary else ('x86',))}
    commands = []
    for name in sorted(outputs):
        arch = 'x86' if '-x86.' in name or not primary else 'x64'
        cmd = [tools[arch]['path'], '-std=c++17', '-O2', '-Wall', '-Wextra', '-Wl,--no-insert-timestamp',
               '-municode', '-static', 'windows/voice_helper.cpp', '-o', str(folder / name), '-lwinmm', '-lbcrypt']
        commands.append(dict(output=name, exit_code=0, command=cmd))
    return dict(schema_version=2, tests_build=False, source_stable=True, compilers_stable=True, exit_code=0,
                changed_during_build=[], compilers_changed=[], build_scope='production' if primary else 'voice-helper-only',
                project_root=str(project), output_root=str(folder), commands=commands, compilers=tools,
                inputs_sha256=tool.source_inputs(project), outputs={k: sha(v) for k, v in outputs.items()})


def fixtures(folder):
    project = folder / 'source'
    for file in ('windows/voice_helper.cpp', 'tools/build_windows_personal.py', 'tools/build_windows.sh',
                 'third_party/sherpa/c-api.h', 'data/pinyin.tsv', 'data/symbols.tsv'):
        write(project / file, b'synthetic')
    write(project / 'data/SHERPA-ONNX-LICENSE.txt', LICENSE.encode())
    model = write(project / 'docs/voice-model-source.json', MODEL)
    args, records = {}, {}
    for arch in ('x64', 'x86'):
        records_to_pack = libraries(arch, provider=arch == 'x86')
        if arch == 'x64':
            records_to_pack.append((root(arch) + '/' + tool.HEADER, b'synthetic \t'))
        payload = tar(records_to_pack)
        args[arch + '_archive'] = write(folder / 'release' / release(arch), payload)
        records[arch] = dict(archive=release(arch), bytes=len(payload), sha256=sha(payload))
    deps = write(project / 'docs/speech-dependencies.json',
                 {'version': 'fixture', 'sherpa-windows-asr': records['x64'],
                  'vendored_c_api_header': dict(source_archive='sherpa-windows-asr', member=tool.HEADER,
                                                local_sha256=sha(b'synthetic'))})
    extra = write(project / 'docs/windows-speech-x86.json',
                  {'schema_version': 1, 'version': 'fixture', 'dependencies_sha256': tool.digest(deps),
                   'sherpa-windows-asr-x86': records['x86']})
    args['models_zip'] = write(folder / 'pack/wangshu-voice-zh-en-v1.zip', packed(SEEDS))
    helper = write(folder / 'x86' / tool.HELPER, header('x86', False, 'INERT-SYNTHETIC'))
    args['x86_build'] = write(helper.parent / tool.X86_RECEIPT,
                              build(project, helper.parent, {tool.HELPER: helper.read_bytes()}))
    args['x86_sha256'] = tool.digest(args['x86_build'])
    executables = {n: header(a, dll, 'INERT-' + n) for n, (a, dll) in bundle.ARCHITECTURES.items()}
    members = {**executables, tool.PRODUCTION: encoded(build(project, folder / 'x64', executables, True))}
    for name in ('install.cmd', 'uninstall.cmd', 'registration.cmd', 'INSTALL.md', 'PERSONAL-DATA.md',
                 'data/pinyin.tsv', 'data/symbols.tsv', 'data/SHERPA-ONNX-LICENSE.txt', 'evidence/runtime.json'):
        members[name] = (project / name).read_bytes() if name.startswith('data/') else b'inert fixture\n'
    archive = write(folder / 'base/wangshu-ime-windows-personal-dev.zip', packed(members))
    args.update(archive=archive, sha256=tool.digest(archive))
    args['receipt'] = write(archive.parent / 'artifact.json',
                            dict(schema_version=2, state='PASS', evidence_kind='PE_EXECUTOR_OBSERVATION',
                                 synthetic_fixture='INERT TEST ONLY', archive=archive.name, bytes=archive.stat().st_size,
                                 sha256=args['sha256'], zip_crc_and_all_member_sha256='PASS',
                                 runtime_sha256=sha(members['evidence/runtime.json']),
                                 source_stable_and_full_input_membership='PASS', voice_models_or_engine_included=False,
                                 members_sha256={k: sha(v) for k, v in members.items()}))
    args['receipt_sha256'] = tool.digest(args['receipt'])
    return project, args, model, deps, extra


class Contract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = scratch / 'SYNTHETIC-ONLY'
        folder.mkdir()
        cls.output = folder / 'metadata/voice.json'
        cls.output.parent.mkdir()
        project, cls.args, model, deps, extra = fixtures(folder)
        pack = cls.args['models_zip']
        for module, options in (
                (bundle, dict(PROJECT=project, X86_LOCK_SHA256=tool.digest(extra))),
                (tool, dict(PROJECT=project, X86_LOCK_SHA256=tool.digest(extra), DEPENDENCIES=tool.digest(deps),
                            MODEL_LOCKS={tool.digest(model)}, MODEL_PACK=(pack.stat().st_size, tool.digest(pack)),
                            NOTICE=(len(NOTICE), sha(NOTICE))))):
            change = patch.multiple(module, **options)
            change.start()
            cls.addClassCleanup(change.stop)

    def test_full_chain_matches_the_existing_companion_verifier(self):
        preflight = tool.generate(**self.args)
        self.assertFalse(preflight['written'])
        self.assertFalse(self.output.exists())
        result = tool.generate(output=self.output, **self.args)
        self.assertEqual(result['voice_sha256'], preflight['voice_sha256'])
        lock = bundle.checked_manifest(self.output, result['voice_sha256'])
        self.assertEqual(result['members'], 17)
        self.assertEqual(set(lock['sources']['runtimes']['x86']['files']), tool.TARGETS)
        self.assertEqual(set(lock['sources']['runtimes']['x64']['files']), tool.LIBRARIES)
        self.assertEqual(lock['sources']['header']['normalized_sha256'], sha(b'synthetic'))
        self.assertNotEqual(lock['sources']['header']['archive_member_sha256'], sha(b'synthetic'))
        self.assertEqual(lock['members_sha256']['voice/voice-x86/' + tool.HELPER],
                         tool.digest(self.args['x86_build'].parent / tool.HELPER))
        self.assertTrue(result['written'])
        self.assertEqual(result['runtime'], 'NOT_RUN')
        with self.assertRaises(ValueError):
            tool.generate(output=self.output, **self.args)

    def test_external_pins_and_no_staging(self):
        for name in ('sha256', 'x86_sha256', 'receipt_sha256'):
            with self.subTest(key=name), self.assertRaises(ValueError):
                tool.generate(**{**self.args, name: 'f' * 64})
        with self.assertRaises(ValueError):
            tool.generate(**{**self.args, 'x64_archive': self.args['x86_archive']})
        with self.assertRaises(ValueError):
            tool.generate(**self.args, output=self.args['archive'].parent / 'shadow.json')
        wrong = dict(self.args, x64_archive=self.output.parent / release('x64'))
        argv = [str(wrong.pop('archive')), '--verify-only']
        for key, value in wrong.items():
            argv.extend(['--' + key.replace('_', '-'), str(value)])
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertEqual(tool.main(argv), 3)
        self.assertEqual(json.loads(errors.getvalue())['state'], 'BLOCKED')

    def test_reject_stale_and_relabelled_helper(self):
        receipt = tool.read_json(self.args['x86_build'])
        inputs = tool.source_inputs(tool.PROJECT)
        root_path = self.args['x86_build'].parent
        for label in ('command', 'compiler', 'wrong source', 'scope', 'root', 'duplicate', 'failed'):
            bad = copy.deepcopy(receipt)
            if label == 'command':
                bad['commands'][0]['command'][8] = 'windows/other.cpp'
            elif label == 'compiler':
                bad['compilers']['x64'] = bad['compilers'].pop('x86')
            elif label == 'wrong source':
                bad['inputs_sha256']['windows/voice_helper.cpp'] = '0' * 64
            elif label == 'scope':
                bad['build_scope'] = 'production'
            elif label == 'root':
                bad['output_root'] = str(root_path.parent)
            elif label == 'duplicate':
                bad['commands'] *= 2
            elif label == 'failed':
                bad['commands'][0]['exit_code'] = 1
            with self.subTest(case=label), self.assertRaises(ValueError):
                tool.helper_build(bad, inputs, 'x86', root_path)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Pass a new synthetic scratch directory outside the source checkout')
    scratch = Path(sys.argv.pop()).absolute()
    tool.ordinary(scratch.parent, directory=True)
    if scratch.is_relative_to(tool.PROJECT):
        raise SystemExit('Use a directory outside the source checkout')
    scratch.mkdir()
    unittest.main(verbosity=2)
