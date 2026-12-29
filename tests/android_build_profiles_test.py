"""Dry-run the Android build entry. Gradle and device tools never run here."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch


ENTRY = Path(__file__).resolve().parents[1] / 'tools' / 'build_android.py'
spec = importlib.util.spec_from_file_location('android_build', ENTRY)
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


class BuildSelection(unittest.TestCase):
    def invoke(self, *args, status=0):
        def ready(flavor):
            return ({'ready': True, 'flavor': flavor}, 'java', 'gradle', 'sdk')

        stdout = io.StringIO()
        with patch.object(sys, 'argv', ['build_android.py', *args]), \
             patch.object(build, 'inspect', side_effect=ready), \
             patch.object(build.subprocess, 'run') as run, \
             patch.dict(build.os.environ, {'GRADLE_USER_HOME': 'cache', 'wangshuDevXasr': '1'}, clear=True), \
             contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(io.StringIO()):
            run.return_value.returncode = 0
            if status:
                with self.assertRaises(SystemExit) as error:
                    build.main()
                self.assertEqual(error.exception.code, status)
                run.assert_not_called()
                return
            self.assertEqual(build.main(), 0)
            report = json.loads(stdout.getvalue())
            if '--preflight' in args:
                run.assert_not_called()
                return report
            run.assert_called_once()
            argv = run.call_args.args[0]
            self.assertEqual(argv[:5], ['gradle', '--offline', '--no-daemon', '--console=plain',
                                        '-Pandroid.builder.sdkDownload=false'])
            self.assertEqual(run.call_args.kwargs['cwd'], build.ROOT / 'android')
            return report, argv[5:]

    def test_default_and_preview_never_select_lab(self):
        for args, suffix in [((), ''), (('--flavor', 'typingPreview'), '.typingpreview')]:
            report, command = self.invoke(*args)
            self.assertEqual(report['expected_application_id'], 'org.wangshu.ime' + suffix)
            self.assertFalse(report['dev_xasr'])
            self.assertFalse(any('wangshuDevXasr' in token for token in command))

    def test_dev_profile_is_explicit_and_keeps_full_task_names(self):
        report, command = self.invoke('--dev-xasr')
        self.assertEqual(report['expected_application_id'], 'org.wangshu.ime.xasrlab')
        self.assertTrue(report['dev_xasr'])
        self.assertEqual(command, ['-PwangshuDevXasr=1', 'assembleFullDebug',
                                   'assembleFullDebugAndroidTest', 'lintFullDebug'])
        self.assertEqual(self.invoke('--dev-xasr', '--preflight'), report)

    def test_unknown_tasks_and_cross_profile_requests_do_not_launch(self):
        for args in [('--dev-xasr', '--flavor', 'typingPreview'),
                     ('--dev-xasr', 'assembleTypingPreviewDebug'), ('--dev-xasr', 'installFullDebug'),
                     ('--dev-xasr', 'clean'), ('--dev-xasr', 'publish'), ('--dev',),
                     ('--', '-PwangshuDevXasr=1'), ('-PwangshuDevXasr=1',)]:
            with self.subTest(args=args):
                self.invoke(*args, status=2)


if __name__ == '__main__':
    unittest.main()
