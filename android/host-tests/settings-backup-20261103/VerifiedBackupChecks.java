package org.wangshu.ime;

import android.content.ContentResolver;
import android.net.Uri;
import java.io.*;
import java.util.Arrays;

/** Synthetic document-provider streams. The Android document picker is not involved. */
public final class VerifiedBackupChecks {
    static final Uri TARGET = Uri.parse("content://synthetic/export");
    enum Behavior { OK, SHORT, EXTRA, CHANGED, NOT_TRUNCATED, NO_READER, READ_ERROR,
                    NO_WRITER, WRITE_ERROR, WRITE_CLOSE_ERROR, READ_CLOSE_ERROR, CHUNKED, STALLED }
    static final class Provider extends ContentResolver {
        final Behavior behavior;
        byte[] file = {1, 2, 3};
        int writes, reads;
        boolean closed;
        Provider(Behavior behavior) { this.behavior = behavior; }
        @Override public OutputStream openOutputStream(Uri uri, String mode) throws FileNotFoundException {
            if (uri != TARGET || ++writes != 1) throw new AssertionError("unexpected write");
            if (behavior == Behavior.NO_WRITER) return null;
            if (behavior == Behavior.WRITE_ERROR) throw new FileNotFoundException("synthetic open failure");
            return new ByteArrayOutputStream() {
                @Override public void close() throws IOException {
                    closed = true;
                    file = toByteArray();
                    if (behavior == Behavior.WRITE_CLOSE_ERROR) throw new IOException("synthetic close");
                    if (behavior == Behavior.SHORT) file = Arrays.copyOf(file, file.length - 1);
                    if (behavior == Behavior.EXTRA || (behavior == Behavior.NOT_TRUNCATED && !mode.equals("wt")))
                        file = Arrays.copyOf(file, file.length + 1);
                    if (behavior == Behavior.CHANGED) file[file.length / 2] ^= 1;
                }
            };
        }
        @Override public InputStream openInputStream(Uri uri) throws FileNotFoundException {
            if (uri != TARGET || ++reads != 1 || !closed) throw new AssertionError("read before close or wrong target");
            if (behavior == Behavior.NO_READER) return null;
            if (behavior == Behavior.READ_ERROR) throw new FileNotFoundException("synthetic read");
            return new ByteArrayInputStream(file) {
                @Override public int read(byte[] b, int off, int len) {
                    if (behavior == Behavior.STALLED) return 0;
                    return super.read(b, off, behavior == Behavior.CHUNKED ? Math.min(7, len) : len);
                }
                @Override public void close() throws IOException {
                    if (behavior == Behavior.READ_CLOSE_ERROR) throw new IOException("synthetic close");
                }
            };
        }
    }

    public static void main(String[] unused) {
        int failed = 0, checks = 0;
        for (Behavior behavior : Behavior.values()) {
            Provider provider = new Provider(behavior);
            byte[] bytes = new byte[16391];
            for (int i = 0; i < bytes.length; i++) bytes[i] = (byte)(i * 37 + 13);
            boolean allowed = behavior == Behavior.OK || behavior == Behavior.CHUNKED || behavior == Behavior.NOT_TRUNCATED;
            boolean accepted = true;
            try { VerifiedBackup.write(provider, TARGET, bytes); } catch (IOException expectedFailure) { accepted = false; }
            boolean pass = accepted == allowed && provider.writes == 1 &&
                    (!accepted || (provider.reads == 1 && Arrays.equals(bytes, provider.file)));
            System.out.println((pass ? "PASS " : "FAIL ") + behavior + " accepted=" + accepted + " reads=" + provider.reads);
            if (!pass) failed++;
            checks++;
        }
        System.out.println("checks=" + checks + " failed=" + failed);
        if (failed != 0) throw new AssertionError("unexpected backup acknowledgments");
    }
}
