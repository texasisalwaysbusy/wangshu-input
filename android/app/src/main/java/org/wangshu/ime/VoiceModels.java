package org.wangshu.ime;

import android.content.Context;
import java.io.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.*;

/** One reviewed, compile-time model per application. No runtime profile inference. */
final class VoiceModels {
    static final Object MODEL_FILES_LOCK = new Object();
    static final String VERSION = BuildConfig.DEV_XASR
            ? "dev-xasr-480ms-2026-06-05-v1" : "zipformer-zh-en-2023-02-20-v1";
    static final String[] NAMES = {"encoder.onnx", "decoder.onnx", "joiner.onnx", "tokens.txt"};
    static final long[] SIZES = BuildConfig.DEV_XASR
            ? new long[]{155278641L, 11309084L, 2581422L, 58806L}
            : new long[]{181895032L, 13876452L, 3228404L, 56317L};
    static final String[] HASHES = BuildConfig.DEV_XASR ? new String[]{
            "908596dcc137a73b95be908ca55e88caa1b3dbbe8027c171615f4b0609c5eb1e",
            "a1cbc9eac2d5e3fb6617a218c67ad6daaa7f4e0fd225f08b2c22ab0413c8c257",
            "aedb7fa697b2ab43f20499826fff7c997eea7d67db77be97769aeeeb726e63b3",
            "b818a60878b9aae978cbb8ad594acbd403d76d1af2e31ef4197c84e2dbdba27c"
    } : new String[]{
            "8fa764187a261844f859d7143ebaa563af5d10adfece4c18a8f414c88cba2a9b",
            "2e3b5ec371f8899ee6acd829fd753ba45772df57a91bdf37cde3136354e7db7d",
            "1ed689c5ed19dbaa725d9d191bb4822b5f4855a39e1ffd28cbc1f340d25b2ee0",
            "a8e0e4ec53810e433789b54a5c0134a7eaa2ffca595a6334d54c00da858841d3"
    };
    private static final String NOTICE = "NOTICE.txt";
    private static final long NOTICE_SIZE = 11877L;
    private static final String NOTICE_SHA = BuildConfig.DEV_XASR
            ? "9db6fdedfe02872a1eaed1b1c37e98f29f2c88cec8537537cfb9b8490bf13325" : "";
    private static final String ZIP_SHA = BuildConfig.DEV_XASR
            ? "bca3ef4a175eaaf8991103acfc42d8fdbc3f89b63696809c90dedd5358335f38" : "";
    private static final long ZIP_SIZE = 169240342L;

    private static boolean allowed(Context c) {
        return !BuildConfig.BASIC_TYPING_PREVIEW && (!BuildConfig.DEV_XASR
                || "org.wangshu.ime.xasrlab".equals(c.getPackageName()));
    }

    static File folder(Context c) {
        return new File(c.getFilesDir(), "voice/" + VERSION);
    }

    private static byte[] marker() {
        String value = BuildConfig.DEV_XASR ? VERSION + "\n" + ZIP_SHA : VERSION;
        return value.getBytes(java.nio.charset.StandardCharsets.UTF_8);
    }

    static boolean available(Context c) {
        if (!allowed(c)) return false;
        File f = folder(c);
        File verified = new File(f, "verified");
        if (!verified.isFile()) return false;
        if (BuildConfig.DEV_XASR && (verified.length() != marker().length
                || new File(f, NOTICE).length() != NOTICE_SIZE)) return false;
        for (int i = 0; i < NAMES.length; i++)
            if (new File(f, NAMES[i]).length() != SIZES[i]) return false;
        return true;
    }

    private static MessageDigest digest() throws IOException {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IOException("无法校验离线语音模型", e);
        }
    }

    private static void checkInterrupted() throws InterruptedIOException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException("操作已取消");
    }

    private static boolean markerMatches(File directory) throws IOException {
        try (InputStream in = new FileInputStream(new File(directory, "verified"))) {
            for (byte b : marker())
                if (in.read() != (b & 255)) return false;
            return in.read() == -1;
        }
    }

    // Called under MODEL_FILES_LOCK before recognizer construction or on re-import.
    static void verifyForLoad(Context context) throws IOException {
        if (!available(context)) throw new IOException("离线语音模型未就绪，请重新导入语音包");
        File directory = folder(context);
        byte[] buffer = new byte[65536];
        if (BuildConfig.DEV_XASR) {
            if (!markerMatches(directory)) throw new IOException("研发语音包标识不符");
            verifyFile(new File(directory, NOTICE), NOTICE_SIZE, NOTICE_SHA, buffer);
        }
        for (int i = 0; i < NAMES.length; i++)
            verifyFile(new File(directory, NAMES[i]), SIZES[i], HASHES[i], buffer);
    }

    private static void verifyFile(File file, long length, String expected, byte[] buffer) throws IOException {
        try (InputStream in = new FileInputStream(file)) {
            consume(in, null, length, expected, buffer);
        }
    }

    // Hash the raw X archive beneath ZIP read-ahead, including the central directory.
    private static final class Archive extends InputStream {
        private final InputStream raw;
        private final MessageDigest sha;
        private long count;
        private final byte[] one = new byte[1];

        Archive(InputStream stream) throws IOException {
            raw = stream;
            sha = BuildConfig.DEV_XASR ? digest() : null;
        }
        @Override public int read() throws IOException {
            return read(one, 0, 1) < 0 ? -1 : one[0] & 255;
        }
        @Override public int read(byte[] b, int offset, int length) throws IOException {
            checkInterrupted();
            if (!BuildConfig.DEV_XASR) return raw.read(b, offset, length);
            int n = raw.read(b, offset, (int)Math.min(length, ZIP_SIZE - count + 1));
            if (n > 0) {
                count += n;
                if (count > ZIP_SIZE) throw new IOException("研发语音包超出规定大小");
                sha.update(b, offset, n);
            }
            return n;
        }
        // The caller owns raw and closes it before any directory is committed.
        void finish(byte[] buffer) throws IOException {
            while (read(buffer, 0, buffer.length) != -1) checkInterrupted();
            if (count != ZIP_SIZE || !ZIP_SHA.equals(hex(sha.digest())))
                throw new IOException("请选择完整的 X-ASR 研发语音包");
        }
    }

    private static void consume(InputStream source, File destination, long length, String expected,
                                byte[] buffer) throws IOException {
        MessageDigest sha = digest();
        long size = 0;
        // Batch the small chunks produced by ZipInputStream on a real import.
        try (FileOutputStream file = destination == null ? null : new FileOutputStream(destination);
             BufferedOutputStream out = file == null ? null :
                     new BufferedOutputStream(new java.security.DigestOutputStream(file, sha), 65536)) {
            int n;
            while ((n = source.read(buffer)) != -1) {
                checkInterrupted();
                size += n;
                if (size > length) throw new IOException("语音模型大小不符");
                if (out == null) sha.update(buffer, 0, n);
                else out.write(buffer, 0, n);
            }
            if (out != null) {
                out.flush();
                file.getFD().sync();
            }
        }
        checkInterrupted();
        if (size != length || !expected.equals(hex(sha.digest())))
            throw new IOException("语音模型校验失败，原有输入数据未改变");
    }

    // A null staging directory performs the identical checks without writing files.
    // The caller owns input. Entry names are always mapped to the fixed allowlist.
    static void readArchive(InputStream input, File staging) throws IOException {
        if (BuildConfig.BASIC_TYPING_PREVIEW) throw new UnsupportedOperationException(PreviewFeatures.VOICE_UNAVAILABLE);
        if (input == null) throw new IOException("无法读取本地语音包");
        Archive source = new Archive(input);
        boolean[] found = new boolean[NAMES.length];
        byte[] buffer = new byte[65536];
        boolean noticeSeen = false;
        int entries = 0;
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(source))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                checkInterrupted();
                if (++entries > 5) throw new IOException("语音包文件数超出固定模型范围");
                String name = entry.getName();
                int i = Arrays.asList(NAMES).indexOf(name);
                if (i < 0) {
                    if (!NOTICE.equals(name) || noticeSeen || entry.isDirectory())
                        throw new IOException("语音包含未知或重复文件");
                    noticeSeen = true;
                    if (BuildConfig.DEV_XASR) {
                        consume(zip, staging == null ? null : new File(staging, NOTICE),
                                NOTICE_SIZE, NOTICE_SHA, buffer);
                    } else {
                        long bytes = 0;
                        int n;
                        while ((n = zip.read(buffer)) != -1) {
                            checkInterrupted();
                            if ((bytes += n) > 65536) throw new IOException("说明文件过大");
                        }
                    }
                    continue;
                }
                if (found[i] || entry.isDirectory()) throw new IOException("语音包文件重复或无效");
                found[i] = true;
                consume(zip, staging == null ? null : new File(staging, NAMES[i]), SIZES[i], HASHES[i], buffer);
            }
            for (boolean value : found) if (!value) throw new IOException("语音包不完整");
            if (BuildConfig.DEV_XASR) {
                if (!noticeSeen) throw new IOException("缺少 X-ASR 研发语音包说明");
                source.finish(buffer);
            }
        }
        checkInterrupted();
    }

    // Import worker only. Keep available() a cheap check on the keyboard path.
    private static boolean matchesInstallation(Context c, File target) throws InterruptedIOException {
        synchronized (MODEL_FILES_LOCK) {
            checkInterrupted();
            if (!target.equals(folder(c)) || !available(c)) return false;
            try {
                File expected = new File(target.getParentFile().getCanonicalFile(), VERSION);
                if (!expected.equals(target.getCanonicalFile())) return false;
                File[] members = target.listFiles();
                if (members == null || members.length != NAMES.length + (BuildConfig.DEV_XASR ? 2 : 1))
                    return false;
                for (File member : members)
                    if (!member.isFile() || !new File(expected, member.getName()).equals(member.getCanonicalFile()))
                        return false;
                // The production loader supports older markers. Only a current,
                // byte-exact receipt qualifies for a no-op import.
                if (!BuildConfig.DEV_XASR && !markerMatches(target)) return false;
                verifyForLoad(c);
                checkInterrupted();
                return true;
            } catch (InterruptedIOException cancelled) {
                throw cancelled;
            } catch (IOException stale) {
                checkInterrupted();
                return false;
            }
        }
    }

    static synchronized void install(Context c, InputStream input) throws IOException {
        File target, parent, temp = null;
        boolean reuse;
        boolean success = false;
        try {
            try (InputStream source = input) {
                if (BuildConfig.BASIC_TYPING_PREVIEW)
                    throw new UnsupportedOperationException(PreviewFeatures.VOICE_UNAVAILABLE);
                if (!allowed(c)) throw new IOException("研发语音包与应用不匹配");
                checkInterrupted();
                target = folder(c);
                parent = target.getParentFile();
                reuse = matchesInstallation(c, target);
                if (!reuse) {
                    if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("无法创建语音目录");
                    File staging = new File(parent, "import-" + UUID.randomUUID() + ".part");
                    if (!staging.mkdir()) throw new IOException("无法准备语音包");
                    temp = staging;
                }
                // Never hold the model lock across provider reads or close.
                // A null destination still validates the incoming archive.
                readArchive(source, temp);
            }
            checkInterrupted();
            if (reuse) {
                if (!matchesInstallation(c, target))
                    throw new IOException("校验期间本地语音模型已改变，请重新导入");
                return;
            }
            try (FileOutputStream file = new FileOutputStream(new File(temp, "verified"))) {
                file.write(marker());
                file.getFD().sync();
            }
            synchronized (MODEL_FILES_LOCK) {
                checkInterrupted();
                File previous = null;
                if (target.exists()) {
                    previous = new File(parent, "previous-" + UUID.randomUUID());
                    if (!target.renameTo(previous))
                        throw new IOException("无法保留旧模型副本，现有数据未修改");
                }
                if (!temp.renameTo(target)) {
                    if (previous != null && !previous.renameTo(target))
                        throw new IOException("新模型提交失败；旧副本仍保留，可再次导入修复");
                    throw new IOException("无法提交已校验语音包，旧模型已恢复");
                }
                success = true;
            }
        } finally {
            if (!success && temp != null) removeTemporary(temp);
        }
    }

    private static void removeTemporary(File f) {
        File[] entries = f.listFiles();
        if (entries != null) for (File entry : entries) entry.delete();
        f.delete();
    }

    private static String hex(byte[] b) {
        StringBuilder s = new StringBuilder();
        for (byte v : b) s.append(String.format(Locale.ROOT, "%02x", v & 255));
        return s.toString();
    }
}
