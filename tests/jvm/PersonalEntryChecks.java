package org.wangshu.ime;

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;
import org.json.JSONObject;

/** Host only. Supply a new directory under the synthetic fixture root.
 *  Uses real dictionary edits and recovery, with the JVM AtomicFile and directory-sync adapters. */
public final class PersonalEntryChecks {
    private static int passed;

    private static void check(boolean condition, String label) {
        if (!condition) throw new AssertionError(label);
        ++passed;
        System.out.println("PASS " + label);
    }

    private interface Step { void apply() throws Exception; }

    private static void stale(Step step, String label) throws Exception {
        try {
            step.apply();
            throw new AssertionError(label);
        } catch (PersonalStore.StaleDataException expected) {
            check(true, label);
        }
    }

    private static void run(Path dir, String type) throws Exception {
        Path path = dir.resolve(type + ".json");
        PersonalStore store = new PersonalStore(path.toFile());
        PersonalStore.EntryRows initial = store.editorRows(type);
        store.saveEntry(initial.source, -1, null, "wan", "晚");
        stale(() -> store.saveEntry(initial.source, -1, null, "qing", "晴"),
              type + " cannot reuse a consumed add");

        PersonalStore.EntryRows page = store.editorRows(type);
        PersonalStore.EntryRows otherPage = store.editorRows(type);
        JSONObject item = page.items.getJSONObject(0);
        byte[] original = Files.readAllBytes(path);
        store.saveEntry(otherPage.source, 0, item, "wan", "晚");
        check(page.source.current(store) && Arrays.equals(original, Files.readAllBytes(path)),
              type + " unchanged publication preserves another page");

        PersonalStore other = new PersonalStore(path.toFile());
        stale(() -> other.deleteEntry(page.source, 0, item),
              type + " matching content in another owner");
        stale(() -> store.deleteEntry(page.source, 1, item), type + " out of range");
        stale(() -> store.deleteEntry(page.source, 0, new JSONObject()), type + " different item");
        byte[] backup = store.confirmBackup(store.prepareBackup(false), false);
        PersonalStore.ExactPreview plan = store.prepareExact(backup);
        check(page.source.current(store), type + " preview alone does not replace data");
        Path archive = store.confirmExact(plan, backup).toPath();
        check(Arrays.equals(original, Files.readAllBytes(archive.resolve(path.getFileName()))),
              type + " archive retains the pre-restore generation");
        stale(() -> store.saveEntry(page.source, 0, item, "qing", "晴"), type + " same-data restore");
        stale(() -> store.deleteEntry(otherPage.source, 0, item), type + " other page after restore");

        PersonalStore.EntryRows fresh = store.editorRows(type);
        store.deleteEntry(fresh.source, 0, item);
        store.saveEntry(store.editorRows(type).source, -1, null, "wan", "晚");
        stale(() -> store.deleteEntry(fresh.source, 0, item), type + " deletion and recreation");
        PersonalStore.EntryRows reopened = store.editorRows(type);
        store.saveEntry(reopened.source, 0, item, "qing", "晴");
        check("晴".equals(new PersonalStore(path.toFile()).editorRows(type)
              .items.getJSONObject(0).getString("text")), type + " fresh edit survives reopen");

        PersonalStore.EntryRows visible = store.editorRows(type);
        JSONObject latest = visible.items.getJSONObject(0);
        PersonalStore writer = new PersonalStore(path.toFile());
        writer.saveEntry(writer.editorRows(type).source, -1, null, "xue", "雪");
        byte[] updated = Files.readAllBytes(path);
        stale(() -> store.deleteEntry(visible.source, 0, latest), type + " other writer before publish");
        check(Arrays.equals(updated, Files.readAllBytes(path)) && !visible.source.current(store),
              type + " retained external bytes and invalidated display");

        PersonalStore.EntryRows ready = store.editorRows(type);
        Path stage = path.resolveSibling(type + ".json.new");
        Files.write(stage, new byte[]{91}, StandardOpenOption.CREATE_NEW);
        try {
            store.saveEntry(ready.source, 0, latest, "wan", "晚");
            throw new AssertionError(type + " stage allowed a write");
        } catch (PersonalStore.UnconfirmedSaveException expected) {
            check(!ready.source.current(store) && Arrays.equals(updated, Files.readAllBytes(path)),
                  type + " unresolved stage stops stale write");
        }
        Path fault = store.restore(PersonalRecoveryFiles.prepare(path.toFile(), null)).toPath();
        check(Arrays.equals(new byte[]{91}, Files.readAllBytes(fault.resolve(stage.getFileName()))),
              type + " recovery archives the interrupted stage");
        stale(() -> store.deleteEntry(ready.source, 0, latest), type + " old confirmation after recovery");
        store.saveEntry(store.editorRows(type).source, -1, null, "wan", "晚");
        check(new PersonalStore(path.toFile()).editorRows(type).items.length() == 3,
              type + " refreshed page can add after recovery");
    }

    public static void main(String[] args) throws Exception {
        Path base = Path.of(System.getProperty("fixture.root")).toRealPath();
        Path dir = Files.createDirectory(base.resolve("entry-checks"));
        run(dir, "words");
        run(dir, "phrases");
        System.out.println("RESULT checks=" + passed);
    }
}
