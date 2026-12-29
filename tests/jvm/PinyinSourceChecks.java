package org.wangshu.ime;

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Map;
import java.util.stream.Stream;

/**
 * Runs with the same JVM Android stubs as EmojiFavoritesExchange.
 * Pass an empty fixture directory as both working directory and fixture.root.
 * Only synthetic personal data is created under a new child of that directory.
 */
public final class PinyinSourceChecks {
    private static int checks;

    private static void check(boolean condition, String label) {
        if (!condition) throw new AssertionError(label);
        checks++;
        System.out.println("PASS " + label);
    }

    private static void exercise(Path target) throws Exception {
        PersonalStore store = new PersonalStore(target.toFile());
        store.putPhrase(-1, "合成甲", "SHA");
        store.putPhrase(-1, "合成乙", "sha");
        store.putPhrase(-1, "合成\n丙", "sha");
        store.putPhrase(-1, "合成甲", "other");
        store.putPhrase(-1, "无简称", "");
        store.putWord(-1, "sha", "合成乙");
        store.putWord(-1, "sha", "合成丁");

        long revision = store.revision();
        byte[] before = store.export();
        Map<String, PersonalStore.PinyinOrigin> displayed = store.pinyinSources("S'ha");
        String[] expected = {"合成乙", "合成丁", "合成甲", "合成\n丙"};
        check(new ArrayList<>(displayed.keySet()).equals(Arrays.asList(expected)),
                "manual words first, shortcut order and exact text preserved");
        check(displayed.get("合成乙") == PersonalStore.PinyinOrigin.WORD,
                "manual word wins a same-key shortcut collision");
        check(displayed.get("合成甲") == PersonalStore.PinyinOrigin.SHORTCUT
                        && displayed.get("合成\n丙") == PersonalStore.PinyinOrigin.SHORTCUT,
                "short and multiline shortcuts keep their source");
        check(store.pinyinSources("other").size() == 1
                        && store.pinyinSources("other").get("合成甲") == PersonalStore.PinyinOrigin.SHORTCUT,
                "equal text at a different key is independent");
        check(store.pinyinSources("").isEmpty() && store.pinyinSources("sha1").isEmpty(),
                "invalid and absent keys cannot address unkeyed phrases");
        String[] copy = store.words("sha");
        check(Arrays.equals(copy, expected), "text-only API remains source compatible");
        copy[0] = "改写副本";
        check(Arrays.equals(store.words("sha"), expected), "caller cannot mutate stored text");
        boolean rejected = false;
        try {
            displayed.entrySet().iterator().next().setValue(PersonalStore.PinyinOrigin.SHORTCUT);
        } catch (UnsupportedOperationException expectedRefusal) {
            rejected = true;
        }
        check(rejected, "display source is immutable");
        check(revision == store.revision() && Arrays.equals(before, store.export()),
                "lookup changes neither revision nor serialized bytes");

        store.remove("words", 0, store.snapshot().getJSONArray("words").getJSONObject(0));
        check(store.pinyinSources("sha").get("合成乙") == PersonalStore.PinyinOrigin.SHORTCUT,
                "removing the word exposes its shortcut");
        check(displayed.get("合成乙") == PersonalStore.PinyinOrigin.WORD && store.revision() != revision,
                "older immutable snapshot keeps its original provenance");
        store.remove("phrases", 1, store.snapshot().getJSONArray("phrases").getJSONObject(1));
        PersonalStore reopened = new PersonalStore(target.toFile());
        Map<String, PersonalStore.PinyinOrigin> latest = reopened.pinyinSources("sha");
        check(!latest.containsKey("合成乙"), "deleted entries are absent after reopen");
        check(Arrays.equals(reopened.words("sha"), new String[]{"合成丁", "合成甲", "合成\n丙"}),
                "unrelated manual words and shortcuts survive reopen");
        check(latest.get("合成丁") == PersonalStore.PinyinOrigin.WORD
                        && latest.get("合成甲") == PersonalStore.PinyinOrigin.SHORTCUT,
                "source is derived again on load without a format change");
    }

    public static void main(String[] args) throws Exception {
        Path fixture = Paths.get(System.getProperty("fixture.root")).toRealPath();
        if (args.length != 0 || !fixture.equals(Paths.get("").toRealPath())) {
            throw new IllegalArgumentException("Use a dedicated JVM working directory");
        }
        try (Stream<Path> entries = Files.list(fixture)) {
            if (entries.findAny().isPresent()) throw new IllegalArgumentException("Fixture must be empty");
        }
        exercise(Files.createDirectory(fixture.resolve("shortcut-check")).resolve("store.json"));
        System.out.println("CHECKED=" + checks);
    }
}
