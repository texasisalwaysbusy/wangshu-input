"""Check actual VoiceModels archive parsing without installing or extracting a model.

Use an approved JDK, a fresh isolated scratch directory, and both reviewed local
packages. No Android, JNI, microphone, installed application or user store.
python -I -B tests/voice_archive_host_test.py JAVA OUTPUT PRODUCTION_ZIP XASR_ZIP
"""
import argparse
import hashlib
import importlib.util
from pathlib import Path
import subprocess


PROJECT = Path(__file__).resolve().parents[1]
CONFIG = '''package org.wangshu.ime;
final class BuildConfig {
    static final boolean BASIC_TYPING_PREVIEW = %s;
    static final boolean DEV_XASR = %s;
}
final class PreviewFeatures { static final String VOICE_UNAVAILABLE = "unavailable"; }
'''
CONTEXT = '''package android.content;
public class Context {
    private final String name;
    public Context(String name) { this.name = name; }
    public String getPackageName(){ return name; }
    public java.io.File getFilesDir(){ throw new AssertionError("No storage access expected"); }
}
'''
CHECKS = '''package org.wangshu.ime;
import java.io.*;
import java.util.zip.*;
import android.content.Context;

public class VoiceArchiveChecks {
    private static final long LAB_BYTES = 169240342L;
    private static int checks;
    private static void check(boolean ok, String label) {
        if (!ok) throw new AssertionError(label);
        checks++;
    }
    private static void rejected(InputStream stream, String label) throws Exception {
        try (stream) {
            VoiceModels.readArchive(stream, null);
            throw new AssertionError("Accepted " + label);
        } catch (IOException expected) {
            if (label.equals("wrong notice") && !expected.getMessage().contains("校验失败"))
                throw new AssertionError("NOTICE content was not checked");
            check(true, label);
        }
    }
    private static byte[] synthetic(String name, int count) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            zip.putNextEntry(new ZipEntry(name));
            zip.write(new byte[count]);
        }
        return bytes.toByteArray();
    }
    private static class ModifiedEOF extends FilterInputStream {
        private long seen;
        final String mode;
        ModifiedEOF(File source, String mode) throws IOException {
            super(new FileInputStream(source));
            this.mode = mode;
        }
        public int read(byte[] buf, int off, int len) throws IOException {
            if (mode.equals("short")) {
                long left = LAB_BYTES - 1 - seen;
                if (left <= 0) return -1;
                len = (int)Math.min(len, left);
            }
            int n = super.read(buf, off, len);
            if (n > 0) {
                seen += n;
                if (seen == LAB_BYTES) {
                    if (mode.equals("interrupt")) Thread.currentThread().interrupt();
                    if (mode.equals("change")) buf[off + n - 1] ^= 1;
                }
            }
            return n;
        }
    }
    private static void rejectIdentity(String application) throws Exception {
        final boolean[] closed = {false};
        InputStream source = new ByteArrayInputStream(new byte[0]) {
            @Override public void close() { closed[0] = true; }
        };
        try {
            VoiceModels.install(new Context(application), source);
            throw new AssertionError("Unexpected install");
        } catch (IOException | UnsupportedOperationException expected) {
            check(closed[0], "Rejected source must close before any storage access");
        }
    }
    public static void main(String[] args) throws Exception {
        if (BuildConfig.BASIC_TYPING_PREVIEW) {
            rejectIdentity("org.wangshu.ime.typingpreview");
            try {
                VoiceModels.readArchive(new ByteArrayInputStream(new byte[0]), null);
                throw new AssertionError("Preview cannot read a package");
            } catch (UnsupportedOperationException expected) {
                check(true, "Preview gate");
            }
        } else {
            boolean lab = BuildConfig.DEV_XASR;
            File correct = new File(args[lab ? 1 : 0]), wrong = new File(args[lab ? 0 : 1]);
            check(VoiceModels.VERSION.equals(lab ? "dev-xasr-480ms-2026-06-05-v1"
                    : "zipformer-zh-en-2023-02-20-v1"), "Separate model version");
            try (InputStream source = new FileInputStream(correct)) {
                VoiceModels.readArchive(source, null);
                check(true, "Reviewed real package");
            }
            rejected(new FileInputStream(wrong), "opposite profile");
            rejected(new ByteArrayInputStream(synthetic("../encoder.onnx", 0)), "invalid name");
            rejected(new ByteArrayInputStream(synthetic("NOTICE.txt", 65537)), "oversize notice");
            Thread.currentThread().interrupt();
            try {
                rejected(new ByteArrayInputStream(new byte[1]), "cancellation");
                check(Thread.currentThread().isInterrupted(), "Interrupt status retained");
            } finally { Thread.interrupted(); }
            if (lab) {
                rejectIdentity("org.wangshu.ime");
                rejectIdentity("org.wangshu.ime.xasrdev");
                rejected(new ByteArrayInputStream(synthetic("NOTICE.txt", 11877)), "wrong notice");
                rejected(new ModifiedEOF(correct, "short"), "truncated directory");
                rejected(new ModifiedEOF(correct, "change"), "modified end record");
                rejected(new SequenceInputStream(new FileInputStream(correct),
                        new ByteArrayInputStream(new byte[1])), "trailing byte");
                try (InputStream late = new ModifiedEOF(correct, "interrupt")) {
                    VoiceModels.readArchive(late, null);
                    throw new AssertionError("Late cancellation was ignored");
                } catch (InterruptedIOException expected) {
                    check(Thread.currentThread().isInterrupted(), "Late cancellation");
                } finally { Thread.interrupted(); }
            }
        }
        System.out.println("PASS " + args[2] + " " + checks);
    }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('java', 'output', 'production', 'lab'):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('profiles', PROJECT / 'tools/check_voice_profiles.py')
    profiles = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(profiles)
    config = profiles.check_static()
    java = profiles.local_file(args.java)
    packages = [profiles.local_file(args.production), profiles.local_file(args.lab)]
    for path, name in zip(packages, ('production', 'xasr-dev')):
        package = config['profiles'][name]['package']
        if path.stat().st_size != package['bytes']:
            raise SystemExit('Wrong ZIP size')
        with path.open('rb') as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest() != package['sha256']:
                raise SystemExit('Wrong ZIP digest')
    output = args.output.absolute()
    if output.resolve() != output or output.exists() or not output.parent.is_dir():
        raise SystemExit('Use a new directory below an existing scratch directory')
    output.mkdir()
    (output / 'Context.java').write_text(CONTEXT, encoding='utf-8')
    (output / 'VoiceArchiveChecks.java').write_text(CHECKS, encoding='utf-8')
    models = PROJECT / profiles.JAVA / 'VoiceModels.java'
    for key, preview, lab, total in [('production', 'false', 'false', 7),
                                     ('xasr-dev', 'false', 'true', 14),
                                     ('typingPreview', 'true', 'false', 2)]:
        work = output / key
        work.mkdir()
        (work / 'BuildConfig.java').write_text(CONFIG % (preview, lab), encoding='utf-8')
        command = [java, '-XX:-UsePerfData', '-Xmx96m', '-Dfile.encoding=UTF-8']
        subprocess.run([*command, 'com.sun.tools.javac.Main', '-proc:none', '-encoding', 'UTF-8',
                        '-d', work, work / 'BuildConfig.java', output / 'Context.java',
                        output / 'VoiceArchiveChecks.java', models], cwd=work, check=True)
        result = subprocess.run([*command, '-cp', work, 'org.wangshu.ime.VoiceArchiveChecks',
                                 *packages, key], cwd=work, check=True, stdout=subprocess.PIPE)
        if result.stdout.decode('utf-8').strip() != f'PASS {key} {total}':
            raise SystemExit('Unexpected check count')
        print(result.stdout.decode('utf-8').strip())


if __name__ == '__main__':
    main()
