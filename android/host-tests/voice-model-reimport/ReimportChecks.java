package org.wangshu.ime;

import android.content.Context;
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;

final class BuildConfig {
    static final String PROFILE = System.getProperty("profile");
    static final boolean DEV_XASR = PROFILE.equals("X");
    static final boolean BASIC_TYPING_PREVIEW = PROFILE.equals("Preview");
}

final class PreviewFeatures {
    static final String VOICE_UNAVAILABLE = "typing preview";
}

/** Every path belongs to the fresh synthetic store made by run.py. */
public final class ReimportChecks extends Context {
    private final File files;
    private final File installed;
    private final byte[] valid;
    private String application = BuildConfig.DEV_XASR ? "org.wangshu.ime.xasrlab" : "org.wangshu.ime";
    private int failures;

    private ReimportChecks(Path output) throws IOException {
        files = Files.createDirectory(output.resolve(BuildConfig.PROFILE)).toFile();
        installed = VoiceModels.folder(this);
        valid = Files.readAllBytes(output.resolve(BuildConfig.DEV_XASR ? "X.zip" : "P.zip"));
    }

    public File getFilesDir() { return files; }
    public String getPackageName() { return application; }

    private void check(String scenario, boolean passed) {
        System.out.println("REIMPORT " + BuildConfig.PROFILE + " " + scenario + " " +
                (passed ? "PASS" : "FAIL"));
        if (!passed) ++failures;
    }

    private File[] siblings(String prefix) {
        File[] found = installed.getParentFile().listFiles((p, name) -> name.startsWith(prefix));
        return found == null ? new File[0] : found;
    }

    private final class Source extends ByteArrayInputStream {
        boolean staged;
        int closes;
        boolean failClose;
        boolean interruptClose;
        boolean changeOnClose;
        Source(byte[] data) { super(data); }
        @Override public int read(byte[] buffer, int off, int len) {
            if (Thread.holdsLock(VoiceModels.MODEL_FILES_LOCK)) throw new AssertionError("locked read");
            staged |= siblings("import-").length != 0;
            return super.read(buffer, off, len);
        }
        @Override public void close() throws IOException {
            if (Thread.holdsLock(VoiceModels.MODEL_FILES_LOCK)) throw new AssertionError("locked close");
            ++closes;
            if (changeOnClose) damage("encoder.onnx");
            if (interruptClose) Thread.currentThread().interrupt();
            if (failClose) throw new IOException("synthetic close failure");
            super.close();
        }
    }

    private boolean rejected(Source source) {
        try {
            VoiceModels.install(this, source);
            return false;
        } catch (IOException | UnsupportedOperationException expected) {
            return true;
        }
    }

    private byte[] damage(String name) throws IOException {
        Path path = installed.toPath().resolve(name);
        byte[] bytes = Files.readAllBytes(path);
        bytes[0] ^= 1;
        Files.write(path, bytes);
        return bytes;
    }

    private boolean intact() throws IOException {
        synchronized (VoiceModels.MODEL_FILES_LOCK) {
            VoiceModels.verifyForLoad(this);
        }
        String receipt = VoiceModels.VERSION;
        if (BuildConfig.DEV_XASR) {
            byte[] hash;
            try {
                hash = java.security.MessageDigest.getInstance("SHA-256").digest(valid);
            } catch (java.security.NoSuchAlgorithmException impossible) {
                throw new AssertionError(impossible);
            }
            receipt += "\n";
            for (byte b : hash) receipt += String.format(Locale.ROOT, "%02x", b & 255);
        }
        return receipt.equals(Files.readString(installed.toPath().resolve("verified")))
                && siblings("import-").length == 0;
    }

    private void repair(String name, boolean append) throws IOException {
        List<File> before = Arrays.asList(siblings("previous-"));
        Path path = installed.toPath().resolve(name);
        byte[] damaged;
        if (append) {
            Files.write(path, new byte[]{1}, StandardOpenOption.APPEND);
            damaged = Files.readAllBytes(path);
        } else {
            damaged = damage(name);
        }
        VoiceModels.install(this, new Source(valid));
        List<File> after = new ArrayList<>(Arrays.asList(siblings("previous-")));
        boolean kept = after.containsAll(before);
        after.removeAll(before);
        check("repair-" + name + (append ? "-suffix" : ""), kept && after.size() == 1 && intact() &&
                Arrays.equals(damaged, Files.readAllBytes(after.get(0).toPath().resolve(name))));
    }

    private void concurrent() throws Exception {
        int before = siblings("previous-").length;
        CountDownLatch ready = new CountDownLatch(2);
        ExecutorService pool = Executors.newFixedThreadPool(2);
        Callable<Source> task = () -> {
            Source source = new Source(valid);
            ready.countDown();
            if (!ready.await(5, TimeUnit.SECONDS)) throw new AssertionError("start");
            VoiceModels.install(this, source);
            return source;
        };
        try {
            Future<Source> a = pool.submit(task);
            Future<Source> b = pool.submit(task);
            Source left = a.get(10, TimeUnit.SECONDS);
            Source right = b.get(10, TimeUnit.SECONDS);
            check("concurrent", intact() && left.closes == 1 && right.closes == 1 &&
                    !left.staged && !right.staged && siblings("previous-").length == before);
        } finally {
            pool.shutdownNow();
        }
    }

    private void exercise(Path output) throws Exception {
        Source first = new Source(valid);
        if (BuildConfig.BASIC_TYPING_PREVIEW) {
            check("disabled", rejected(first) && first.closes == 1 && !installed.getParentFile().exists());
            return;
        }
        VoiceModels.install(this, first);
        check("fresh", first.staged && first.closes == 1 && intact() && siblings("previous-").length == 0);
        Source again = new Source(valid);
        VoiceModels.install(this, again);
        check("identical", intact() && again.closes == 1 && again.available() == 0 &&
                !again.staged && siblings("previous-").length == 0);

        int before = siblings("previous-").length;
        Source bad = new Source(Files.readAllBytes(output.resolve(BuildConfig.PROFILE + "-bad.zip")));
        check("bad-member", rejected(bad) && bad.closes == 1 && intact());
        Source crossed = new Source(Files.readAllBytes(output.resolve(BuildConfig.DEV_XASR ? "P.zip" : "X.zip")));
        check("crossed", rejected(crossed) && crossed.closes == 1 && intact());
        if (BuildConfig.DEV_XASR) {
            byte[] changed = valid.clone();
            changed[changed.length - 1] ^= 1;
            Source trailer = new Source(changed);
            check("archive-tail", rejected(trailer) && trailer.closes == 1 && intact());
            String original = application;
            application = "org.wangshu.ime";
            Source mismatched = new Source(valid);
            boolean denied = rejected(mismatched);
            application = original;
            check("wrong-app", denied && mismatched.closes == 1 && mismatched.available() == valid.length && intact());
        }
        Source close = new Source(valid);
        close.failClose = true;
        check("close-failed", rejected(close) && close.closes == 1 && intact());
        Source cancel = new Source(valid);
        cancel.interruptClose = true;
        boolean aborted = rejected(cancel);
        boolean signaled = Thread.interrupted();
        check("interrupted", aborted && signaled && cancel.closes == 1 && intact());
        check("no-failure-rotation", siblings("previous-").length == before);

        for (String name : VoiceModels.NAMES) repair(name, false);
        repair("verified", false);
        repair("verified", true);
        if (BuildConfig.DEV_XASR) repair("NOTICE.txt", false);
        concurrent();
        before = siblings("previous-").length;
        Source race = new Source(valid);
        race.changeOnClose = true;
        check("late-change", rejected(race) && race.closes == 1 &&
                siblings("previous-").length == before && siblings("import-").length == 0);
        VoiceModels.install(this, new Source(valid));
        check("recover", intact());
    }

    public static void main(String[] args) throws Exception {
        Path output = Paths.get(args[0]);
        ReimportChecks tests = new ReimportChecks(output);
        tests.exercise(output);
        if (tests.failures != 0) throw new AssertionError(tests.failures + " scenarios failed");
    }
}
