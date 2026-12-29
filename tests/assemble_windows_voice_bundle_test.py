"""Build tiny inert files in a new synthetic directory. Never execute the fixtures."""
import contextlib
import io
import json
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import derive_windows_voice_lock_test as fixture
import assemble_windows_voice_bundle as stage

tool = fixture.tool
bundle = fixture.bundle


class Assembly(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        project, cls.source, model, deps, extra = fixture.fixtures(scratch)
        cls.metadata = scratch / 'metadata'
        cls.metadata.mkdir()
        pack = cls.source['models_zip']
        for module, options in (
                (bundle, dict(PROJECT=project, X86_LOCK_SHA256=tool.digest(extra))),
                (tool, dict(PROJECT=project, X86_LOCK_SHA256=tool.digest(extra),
                            DEPENDENCIES=tool.digest(deps), MODEL_LOCKS={tool.digest(model)},
                            MODEL_PACK=(pack.stat().st_size, tool.digest(pack)),
                            NOTICE=(len(fixture.NOTICE), fixture.sha(fixture.NOTICE))))):
            hook = patch.multiple(module, **options)
            hook.start()
            cls.addClassCleanup(hook.stop)
        target = cls.metadata / 'companion.json'
        saved = tool.generate(output=target, **cls.source)
        cls.params = dict(cls.source, voice_lock=target, voice_sha256=saved['voice_sha256'])
        cls.outputs = scratch / 'outputs'
        cls.outputs.mkdir()

    def test_preflight_and_complete_layout(self):
        dst = self.outputs / 'ready'
        status = stage.stage(**self.params)
        self.assertEqual(status['state'], 'VERIFIED_NOT_STAGED')
        self.assertFalse(dst.exists())
        assembled = stage.stage(destination=dst, **self.params)
        saved = dst / 'READY.json'
        self.assertEqual(tool.digest(saved), assembled['receipt_sha256'])
        self.assertEqual(assembled['state'], 'STAGED_FILES_VERIFIED')
        self.assertEqual(assembled['checks']['state'], 'PASS')
        receipt = json.loads(saved.read_bytes())
        files = bundle.inventory(dst / 'payload')
        self.assertEqual(status['bytes'], sum(p.stat().st_size for p in files.values()))
        self.assertEqual(status['members'], len(files))
        self.assertEqual(receipt['members_sha256'], {n: tool.digest(p) for n, p in files.items()})
        self.assertEqual(set(dst.iterdir()), {saved, dst / 'payload'})
        for key in ('installation', 'registration', 'runtime', 'signature'):
            self.assertEqual(receipt[key], 'NOT_RUN')
        for prefix in bundle.ROOTS.values():
            for name, content in fixture.SEEDS.items():
                self.assertEqual(files[prefix + 'models/' + name].read_bytes(), content)
        self.assertIn(bundle.ROOTS['x86'] + bundle.PROVIDER, files)
        self.assertNotIn(bundle.ROOTS['x64'] + bundle.PROVIDER, files)
        self.assertNotEqual(tool.digest(files['voice/' + bundle.HELPER]),
                            tool.digest(files['voice/voice-x86/' + bundle.HELPER]))
        with self.assertRaises(ValueError):
            stage.stage(destination=dst, **self.params)
        self.assertEqual(tool.digest(saved), assembled['receipt_sha256'])

    def produce(self, name):
        folder = self.outputs / name
        result = stage.stage(destination=folder, **self.params)
        return folder, dict(self.params, check_staged=folder, ready_sha256=result['receipt_sha256'])

    def test_recheck_is_read_only_and_needs_independent_pins(self):
        folder, args = self.produce('recheck')
        frozen = {p: (p.stat().st_mtime_ns, tool.digest(p)) for p in folder.rglob('*') if p.is_file()}
        result = stage.stage(**args)
        self.assertEqual(result['receipt_sha256'], args['ready_sha256'])
        self.assertEqual(result['checks']['state'], 'PASS')
        with self.assertRaises(ValueError):
            stage.stage(**dict(args, ready_sha256='0' * 64))
        with self.assertRaises(ValueError):
            stage.stage(**dict(args, ready_sha256=None))
        with self.assertRaises(ValueError):
            stage.stage(destination=self.outputs / 'other', **args)
        with self.assertRaises(ValueError):
            stage.stage(ready_sha256=args['ready_sha256'], **self.params)
        self.assertEqual(frozen, {p: (p.stat().st_mtime_ns, tool.digest(p))
                                  for p in folder.rglob('*') if p.is_file()})

    def test_reject_rehashed_inconsistent_ready(self):
        folder, args = self.produce('changed-receipt')
        path = folder / 'READY.json'
        with path.open('ab') as f:
            f.write(b'\n')
        with self.assertRaisesRegex(ValueError, 'rederived report'):
            stage.stage(**dict(args, ready_sha256=tool.digest(path)))

    def test_reject_after_staging_even_same_size(self):
        folder, args = self.produce('changed-payload')
        path = folder / 'payload' / 'voice' / 'models' / 'tokens.txt'
        with path.open('r+b') as f:
            first = f.read(1)
            f.seek(0)
            f.write(bytes([first[0] ^ 1]))
        with self.assertRaises(ValueError):
            stage.stage(**args)

    def test_empty_folder_and_unplanned_root_file(self):
        folder, args = self.produce('empty-folder')
        (folder / 'payload' / 'voice' / 'empty').mkdir()
        with self.assertRaisesRegex(ValueError, 'Unexpected staged entry'):
            stage.stage(**args)
        folder, args = self.produce('unplanned')
        fixture.write(folder / 'extra.txt', b'synthetic')
        with self.assertRaisesRegex(ValueError, 'Unexpected staged entry'):
            stage.stage(**args)

    def test_alias_refusal_without_creating_links(self):
        folder, args = self.produce('alias')
        path = folder / 'payload' / bundle.HELPER
        original = Path.lstat

        def lstat(p):
            item = original(p)
            if p == path:
                item = type('Aliased', (), {'st_mode': item.st_mode, 'st_nlink': 2})()
            return item

        with patch.object(Path, 'lstat', lstat), self.assertRaisesRegex(ValueError, 'Aliased input file'):
            stage.stage(**args)

    def test_preflight_rechecks_after_layout(self):
        original = stage.binding
        count = 0

        def changed_after_layout(*args):
            nonlocal count
            count += 1
            lock = original(*args)
            return lock if count == 1 else dict(lock, changed=True)

        with patch.object(stage, 'binding', changed_after_layout):
            with self.assertRaisesRegex(ValueError, 'during preflight'):
                stage.stage(**self.params)
        self.assertEqual(count, 2)

    def test_input_or_output_alias(self):
        for parent in (tool.PROJECT, self.metadata, self.source['archive'].parent,
                       self.source['x86_build'].parent, self.source['x64_archive'].parent,
                       self.source['models_zip'].parent):
            output = parent / 'collision'
            with self.subTest(output=output), self.assertRaises(ValueError):
                stage.stage(destination=output, **self.params)
            self.assertFalse(os.path.lexists(output))
        prior = fixture.write(self.outputs / 'existing' / 'keep', b'unchanged')
        with self.assertRaises(ValueError):
            stage.stage(destination=prior.parent, **self.params)
        self.assertEqual(prior.read_bytes(), b'unchanged')
        with self.assertRaises(ValueError):
            stage.stage(destination=self.outputs / 'NUL.txt', **self.params)

    def test_missing_archive_reports_blocked_and_writes_nothing(self):
        target = self.outputs / 'missing'
        args = dict(self.params)
        args['x86_archive'] = scratch / 'absent' / args['x86_archive'].name
        cmd = [str(args.pop('archive')), '--destination', str(target)]
        for k, v in args.items():
            cmd.extend(['--' + k.replace('_', '-'), str(v)])
        message = io.StringIO()
        with contextlib.redirect_stderr(message):
            self.assertEqual(stage.main(cmd), 3)
        self.assertEqual(json.loads(message.getvalue())['state'], 'BLOCKED')
        self.assertFalse(target.exists())

    def test_bad_pin_or_mixed_build_never_stages(self):
        dest = self.outputs / 'reject'
        for key in ('sha256', 'x86_sha256', 'receipt_sha256', 'voice_sha256'):
            with self.subTest(field=key), self.assertRaises(ValueError):
                stage.stage(destination=dest, **dict(self.params, **{key: '1' * 64}))
            self.assertFalse(dest.exists())
        with self.assertRaises(ValueError):
            stage.stage(destination=dest, **dict(self.params, x86_archive=self.source['x64_archive']))
        self.assertFalse(dest.exists())

    def test_rehashed_inconsistent_source_map_fails_before_creation(self):
        altered = json.loads(self.params['voice_lock'].read_bytes())
        dll = altered['sources']['runtimes']['x86']['files']['onnxruntime.dll']
        dll['member'] = altered['sources']['runtimes']['x64']['files']['onnxruntime.dll']['member']
        data = (json.dumps(altered, sort_keys=True, indent=2) + '\n').encode()
        path = fixture.write(self.metadata / 'mismatched.json', data)
        dest = self.outputs / 'reject-map'
        with self.assertRaises(ValueError):
            stage.stage(destination=dest, **dict(self.params, voice_lock=path, voice_sha256=tool.digest(path)))
        self.assertFalse(dest.exists())

    def test_partial_copy_never_issues_receipt(self):
        dst = self.outputs / 'incomplete'
        with patch.object(stage, 'copy_runtime', side_effect=OSError('synthetic interruption')):
            with self.assertRaises(OSError):
                stage.stage(destination=dst, **self.params)
        self.assertTrue((dst / 'payload' / bundle.HELPER).is_file())
        self.assertFalse((dst / 'READY.json').exists())
        with self.assertRaises(ValueError):
            stage.stage(destination=dst, **self.params)

    def test_refuse_to_reuse_even_a_valid_target(self):
        folder = self.outputs / 'collision'
        folder.mkdir()
        name = 'synthetic.txt'
        data = b'control'
        target = fixture.write(folder / name, data)
        with self.assertRaises(ValueError):
            stage.copy_member(io.BytesIO(data), folder, name, {name: len(data)}, {name: fixture.sha(data)}, set())
        self.assertEqual(target.read_bytes(), data)

    def test_damaged_output_caught_before_receipt(self):
        dst = self.outputs / 'bad-readback'
        original = stage.copy_runtime

        def copy_and_perturb(archive, arch, lock, emit):
            original(archive, arch, lock, emit)
            if arch == 'x86':
                synthetic = dst / 'payload' / 'voice' / 'voice-x86' / 'sherpa-onnx-c-api.dll'
                with synthetic.open('ab') as f:
                    f.write(b'synthetic write failure')

        with patch.object(stage, 'copy_runtime', side_effect=copy_and_perturb):
            with self.assertRaisesRegex(ValueError, 'Staged file mismatch'):
                stage.stage(destination=dst, **self.params)
        self.assertFalse((dst / 'READY.json').exists())


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Pass a new isolated synthetic directory')
    scratch = Path(sys.argv.pop()).absolute()
    tool.ordinary(scratch.parent, directory=True)
    if scratch.is_relative_to(tool.PROJECT):
        raise SystemExit('Keep test inputs outside the checkout')
    scratch.mkdir()
    unittest.main(verbosity=2)
