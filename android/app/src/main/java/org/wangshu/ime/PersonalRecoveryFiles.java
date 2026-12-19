package org.wangshu.ime;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.Channels;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.channels.OverlappingFileLockException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Objects;
import java.util.Set;

import static java.nio.file.LinkOption.NOFOLLOW_LINKS;
import static java.nio.file.StandardCopyOption.ATOMIC_MOVE;
import static java.nio.file.StandardCopyOption.REPLACE_EXISTING;
import static java.nio.file.StandardOpenOption.CREATE;
import static java.nio.file.StandardOpenOption.READ;
import static java.nio.file.StandardOpenOption.WRITE;

/** Explicit recovery of the authored dictionary and phrases from a blocked store. */
final class PersonalRecoveryFiles {
    private static final String[] SUFFIXES = {"", ".bak", ".new", ".pending"};
    private static final int BASE = 0, BACKUP = 1, STAGED = 2, PENDING = 3;
    private static final int MAX_EVIDENCE_BYTES = 16 * PersonalStore.MAX_BYTES;
    private static final Set<Path> ACTIVE_LOCKS = new HashSet<>();

    private PersonalRecoveryFiles() {}

    static final class Lock implements AutoCloseable {
        private final FileChannel channel;
        private final FileLock lock;
        private final Path path;

        private Lock(FileChannel channel, FileLock lock, Path path) {
            this.channel = channel;
            this.lock = lock;
            this.path = path;
        }

        @Override public void close() throws IOException {
            try {
                lock.release();
            } finally {
                try {
                    channel.close();
                } finally {
                    releasePath(path);
                }
            }
        }
    }

    private static void releasePath(Path path) {
        synchronized (ACTIVE_LOCKS) {
            ACTIVE_LOCKS.remove(path);
        }
    }

    private static IOException busy() {
        return new IOException("个人数据正在写入，请稍后重新打开或预览。");
    }

    static Lock lock(File file) throws IOException {
        File absolute = file.getAbsoluteFile();
        Path target = absolute.getParentFile().getCanonicalFile().toPath().resolve(absolute.getName());
        Path path = sidecar(target, ".lock");
        // Avoid opening a second descriptor in this process while its OS lock is active.
        synchronized (ACTIVE_LOCKS) {
            if (!ACTIVE_LOCKS.add(path)) throw busy();
        }
        FileChannel channel = null;
        boolean acquired = false;
        try {
            channel = FileChannel.open(path, CREATE, WRITE, NOFOLLOW_LINKS);
            FileLock lock = channel.tryLock();
            if (lock == null) throw busy();
            acquired = true;
            return new Lock(channel, lock, path);
        } catch (OverlappingFileLockException busy) {
            throw busy();
        } finally {
            if (!acquired) {
                try {
                    if (channel != null) channel.close();
                } finally {
                    releasePath(path);
                }
            }
        }
    }

    private static Path sidecar(Path file, String suffix) {
        return file.resolveSibling(file.getFileName().toString() + suffix);
    }

    private static byte[] readOriginal(Path path, int remaining) throws IOException {
        BasicFileAttributes before;
        try {
            before = Files.readAttributes(path, BasicFileAttributes.class, NOFOLLOW_LINKS);
        } catch (NoSuchFileException missing) {
            return null;
        }
        if (!before.isRegularFile() || before.size() > remaining) {
            throw new IOException("无法安全保留个人数据故障原件，请检查本机文件；文件未替换。");
        }
        try (InputStream input = Channels.newInputStream(FileChannel.open(path, READ, NOFOLLOW_LINKS))) {
            ByteArrayOutputStream output = new ByteArrayOutputStream((int) before.size());
            byte[] block = new byte[8192];
            int count;
            while ((count = input.read(block)) != -1) {
                if (count > remaining - output.size()) throw new PersonalStore.StaleDataException();
                output.write(block, 0, count);
            }
            BasicFileAttributes after = Files.readAttributes(path, BasicFileAttributes.class, NOFOLLOW_LINKS);
            if (!after.isRegularFile() || after.size() != output.size() || before.size() != after.size()
                    || !before.lastModifiedTime().equals(after.lastModifiedTime())
                    || !Objects.equals(before.fileKey(), after.fileKey())) {
                throw new PersonalStore.StaleDataException();
            }
            return output.toByteArray();
        }
    }

    // Read the same committed version as PersonalStore without promoting a backup.
    static byte[] readForExport(File target) throws IOException {
        Path path = target.toPath();
        if (readOriginal(sidecar(path, ".new"), PersonalStore.MAX_BYTES) != null)
            throw new PersonalStore.UnconfirmedSaveException();
        byte[] backup = readOriginal(sidecar(path, ".bak"), PersonalStore.MAX_BYTES);
        return backup != null ? backup : readOriginal(path, PersonalStore.MAX_BYTES);
    }

    private static byte[][] originals(Path file) throws IOException {
        int remaining = MAX_EVIDENCE_BYTES;
        byte[][] result = new byte[SUFFIXES.length][];
        for (int i = 0; i < SUFFIXES.length; i++) {
            result[i] = readOriginal(sidecar(file, SUFFIXES[i]), remaining);
            if (result[i] != null) remaining -= result[i].length;
        }
        return result;
    }

    private static JSONObject readable(byte[] original) {
        if (original == null) return null;
        try {
            return PersonalStore.parse(original);
        } catch (IOException invalid) {
            return null;
        }
    }

    // Byte comparison alone misses a replacement by a distinct file with identical bytes.
    private static Object[][] identity(Path file) throws IOException {
        Object[][] result = new Object[SUFFIXES.length][];
        for (int i = 0; i < SUFFIXES.length; i++) {
            try {
                BasicFileAttributes a = Files.readAttributes(sidecar(file, SUFFIXES[i]),
                        BasicFileAttributes.class, NOFOLLOW_LINKS);
                if (!a.isRegularFile())
                    throw new IOException("无法核对本机数据文件身份，已停止替换。");
                // Some providers expose no file key. In that case identical metadata is not proof of identity.
                result[i] = new Object[]{a.fileKey(), a.creationTime(), a.lastModifiedTime(), a.size()};
            } catch (NoSuchFileException absent) {
                result[i] = null;
            }
        }
        return result;
    }

    // Called only on a strict, validated local snapshot or a payload produced by this class.
    private static JSONObject orderedObject(byte[] bytes) throws IOException {
        try {
            return new JSONObject(new String(bytes, StandardCharsets.UTF_8));
        } catch (JSONException invalid) {
            throw new IOException("个人数据恢复预览无法读取。", invalid);
        }
    }

    // Ignore member order only. Array order, field presence, types and values must all match.
    private static boolean sameValue(Object clean, Object saved) {
        if (clean instanceof JSONObject a && saved instanceof JSONObject b) {
            if (a.length() != b.length()) return false;
            for (Iterator<String> it = a.keys(); it.hasNext();) {
                String key = it.next();
                if (!b.has(key) || !sameValue(a.opt(key), b.opt(key))) return false;
            }
            return true;
        }
        if (clean instanceof JSONArray a && saved instanceof JSONArray b) {
            if (a.length() != b.length()) return false;
            for (int i = 0; i < a.length(); i++) {
                if (!sameValue(a.opt(i), b.opt(i))) return false;
            }
            return true;
        }
        return Objects.equals(clean, saved);
    }

    static final class Plan {
        private final Path file;
        private final byte[][] originals;
        private final byte[] payload;
        final String source;
        private final Object[][] binding;
        final boolean exact;

        private void validate(Path target) throws IOException {
            if (!Arrays.deepEquals(originals, originals(target))
                    || !Arrays.deepEquals(binding, identity(target)))
                throw new PersonalStore.StaleDataException();
        }
        final int words, phrases, favorites;

        private Plan(Path file, byte[][] originals, JSONObject selected, String source,
                     Object[][] binding, boolean exact, byte[] local) throws IOException {
            this.binding = binding;
            this.exact = exact;
            this.file = file;
            this.originals = originals;
            byte[] normalized = PersonalStore.bytes(selected);
            // Keep a valid committed copy byte-for-byte when recovery needs no migration.
            // External imports and normalized legacy records still use the validated output.
            this.payload = local != null && !Arrays.equals(normalized, local)
                    && sameValue(selected, orderedObject(local)) ? local : normalized;
            this.source = source;
            this.words = selected.optJSONArray("words").length();
            this.phrases = selected.optJSONArray("phrases").length();
            this.favorites = PersonalStore.favoriteCount(selected);
        }

        JSONObject data() throws IOException {
            return orderedObject(payload);
        }

        JSONObject canonicalData() throws IOException {
            return PersonalStore.parse(payload);
        }
    }

    static Plan prepareExact(File target, byte[] current, byte[] external) throws IOException {
        JSONObject selected = PersonalStore.parseExact(external);
        Path file = target.toPath().toAbsolutePath().normalize();
        try (Lock ignored = lock(target)) {
            Object[][] binding = identity(file);
            byte[][] snapshot = originals(file);
            if (!Arrays.deepEquals(binding, identity(file))) throw new PersonalStore.StaleDataException();
            if (snapshot[PENDING] != null || snapshot[STAGED] != null)
                throw new PersonalStore.UnconfirmedSaveException();
            byte[] committed = snapshot[BACKUP] != null ? snapshot[BACKUP] : snapshot[BASE];
            JSONObject disk = committed == null ? PersonalStore.empty() : PersonalStore.parse(committed);
            if (!Arrays.equals(PersonalStore.bytes(disk), current)) throw new PersonalStore.StaleDataException();
            return new Plan(file, snapshot, selected, "完整 V2 备份", binding, true, null);
        }
    }

    static Plan prepare(File target, byte[] external) throws IOException {
        Path file = target.toPath().toAbsolutePath().normalize();
        Object[][] binding = identity(file);
        byte[][] originals = originals(file);
        if (!Arrays.deepEquals(binding, identity(file))) throw new PersonalStore.StaleDataException();
        JSONObject primary = readable(originals[BASE]);
        JSONObject backup = readable(originals[BACKUP]);
        JSONObject effective = originals[BACKUP] == null ? primary : backup;
        boolean missing = originals[BASE] == null && originals[BACKUP] == null && originals[STAGED] == null;
        // An abandoned stage must be archived before editing can resume. When
        // the committed copy is readable, this exception only allows that copy.
        boolean localStageRecovery = external == null && originals[STAGED] != null;
        if (originals[PENDING] == null && !localStageRecovery && (effective != null || missing)) {
            throw new IOException("当前个人数据可读。请使用合并导入，保留已有词库与常用语。");
        }
        if (external != null) {
            PersonalStore.ImportData parsed = PersonalStore.importFile(external);
            if (!"JSON".equals(parsed.format)) throw new IOException("故障恢复需要词库与常用语 JSON v1 备份。");
            return new Plan(file, originals, parsed.data, "所选 JSON 备份", binding, false, null);
        }
        if (backup != null) return new Plan(file, originals, backup, "本机上次保留的备份", binding, false, originals[BACKUP]);
        if (primary != null) return new Plan(file, originals, primary, "本机当前文件", binding, false, originals[BASE]);
        throw new IOException("本机没有可读的已保存副本，请选择词库与常用语 JSON 备份。");
    }

    private static void requireContents(Path path, byte[] expected) throws IOException {
        int limit = expected == null ? 0 : expected.length;
        if (!Arrays.equals(expected, readOriginal(path, limit))) throw new PersonalStore.StaleDataException();
    }

    private static void verifyRecovery(Path file, Plan plan, Path archive, byte[][] live,
                                       Object[][] owned) throws IOException {
        // Directory sync can take time. An old preview must not authorize replacing
        // changes made during that wait, or disposing of someone else's sidecars.
        for (int i = 0; i < SUFFIXES.length; i++) {
            Path path = sidecar(file, SUFFIXES[i]);
            if (plan.originals[i] != null) {
                requireContents(archive.resolve(path.getFileName()), plan.originals[i]);
            }
            requireContents(path, live[i]);
        }
        if (!Arrays.deepEquals(owned, identity(file))) throw new PersonalStore.StaleDataException();
    }

    static File restore(File target, Plan plan) throws IOException {
        Path file = target.toPath().toAbsolutePath().normalize();
        if (plan == null || !file.equals(plan.file)) throw new PersonalStore.StaleDataException();
        Path parent = file.getParent();
        try (Lock ignored = lock(target)) {
            plan.validate(file);

            // Preserve every exact original before changing any live file.
            Path archive = Files.createTempDirectory(parent, plan.exact ? "personal-before-" : "personal-fault-");
            for (int i = 0; i < SUFFIXES.length; i++) {
                if (plan.originals[i] != null) {
                    Path copy = archive.resolve(sidecar(file, SUFFIXES[i]).getFileName());
                    SettingsRecoveryFiles.writeNew(copy, plan.originals[i]);
                    if (!Arrays.equals(plan.originals[i], readOriginal(copy, plan.originals[i].length))) {
                        throw new IOException("故障原件备份无法确认，原文件未替换。");
                    }
                }
            }
            Path replacement = archive.resolve("restore.tmp");
            SettingsRecoveryFiles.writeNew(replacement, plan.payload);
            SettingsRecoveryFiles.forceDirectory(archive);
            SettingsRecoveryFiles.forceDirectory(parent);
            plan.validate(file);

            byte[][] live = plan.originals.clone();
            Object[][] owned = plan.binding.clone();
            Path pending = sidecar(file, SUFFIXES[PENDING]);
            if (live[PENDING] == null) {
                live[PENDING] = new byte[]{1};
                SettingsRecoveryFiles.writeNew(pending, live[PENDING]);
                owned[PENDING] = identity(file)[PENDING];
            }
            SettingsRecoveryFiles.forceDirectory(parent);
            requireContents(replacement, plan.payload);
            verifyRecovery(file, plan, archive, live, owned);

            // Keep a readable local backup available if publishing the replacement fails.
            Files.move(replacement, file, ATOMIC_MOVE, REPLACE_EXISTING);
            if (!Arrays.equals(plan.payload, readOriginal(file, PersonalStore.MAX_BYTES))) {
                throw new PersonalStore.UnconfirmedSaveException();
            }
            live[BASE] = plan.payload;
            owned[BASE] = identity(file)[BASE];
            SettingsRecoveryFiles.forceDirectory(archive);
            SettingsRecoveryFiles.forceDirectory(parent);

            verifyRecovery(file, plan, archive, live, owned);
            for (int i : new int[]{BACKUP, STAGED}) {
                if (live[i] == null) continue;
                if (!Arrays.deepEquals(owned, identity(file))) throw new PersonalStore.StaleDataException();
                Files.delete(sidecar(file, SUFFIXES[i]));
                live[i] = null;
                owned[i] = null;
            }
            SettingsRecoveryFiles.forceDirectory(parent);
            verifyRecovery(file, plan, archive, live, owned);
            // A reboot before this unlink persists can only cause another blocked recovery.
            Files.delete(pending);
            return archive.toFile();
        }
    }
}
