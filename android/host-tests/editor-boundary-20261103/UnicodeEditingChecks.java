package org.wangshu.ime;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Map;
import java.util.TreeMap;

/** Run with the unmodified editor fixture and Unicode 17 GraphemeBreakTest.txt. */
public final class UnicodeEditingChecks {
    private static final Map<String, Integer> calls = new TreeMap<>();
    private static final Map<String, Integer> failures = new TreeMap<>();
    private static int row;

    private static void require(boolean ok, String action, int position) {
        calls.merge(action, 1, Integer::sum);
        if (!ok) {
            failures.merge(action, 1, Integer::sum);
            System.out.println("FAIL line=" + row + " action=" + action + " at=" + position);
        }
    }

    private static EditorBoundaryChecks.Fixture fixture(String text, int a, int b) {
        var f = new EditorBoundaryChecks.Fixture();
        f.first.text = text;
        f.first.start = a;
        f.first.end = b;
        f.actions.selection(a, b);
        return f;
    }

    private static void edit(String text, int left, int right, boolean forward) {
        int start = forward ? left : right;
        int target = forward ? right : left;
        var move = fixture(text, start, start);
        require(move.actions.move(forward ? 1 : -1, false) && move.first.start == target
                && move.first.end == target && move.first.selections == 1
                && move.first.text.equals(text), forward ? "right" : "left", start);

        var f = fixture(text, start, start);
        String expected = text.substring(0, left) + text.substring(right);
        boolean accepted = f.actions.delete(forward);
        require(accepted && f.first.text.equals(expected) && f.first.start == left
                && f.first.end == left && f.first.deletes == 1 && f.first.commits == 0
                && f.first.downs == 0, forward ? "forward" : "backward", start);
    }

    private static void protect(String text, int a, int b, boolean forward, String name) {
        var f = fixture(text, a, b);
        boolean accepted = f.actions.delete(forward);
        require(!accepted && f.first.text.equals(text) && f.first.start == a && f.first.end == b
                && f.first.deletes == 0 && f.first.commits == 0 && f.first.downs == 0
                && f.first.finishes == 0 && f.first.selections == 0, name, a);
    }

    public static void main(String[] args) throws Exception {
        int cases = 0;
        for (String raw : Files.readAllLines(Path.of(args[0]))) {
            row++;
            String tokens = raw.split("#", 2)[0].trim();
            if (tokens.isEmpty()) continue;
            StringBuilder text = new StringBuilder();
            ArrayList<Integer> stops = new ArrayList<>();
            for (String token : tokens.split("\\s+")) {
                if ("÷".equals(token)) stops.add(text.length());
                else if (!"×".equals(token)) text.appendCodePoint(Integer.parseInt(token, 16));
            }
            if (stops.size() < 2 || stops.get(0) != 0
                    || stops.get(stops.size() - 1) != text.length()) {
                throw new AssertionError("invalid vector at line " + row);
            }
            cases++;
            String value = text.toString();
            for (int i = 1; i < stops.size(); i++) {
                int left = stops.get(i - 1);
                int right = stops.get(i);
                edit(value, left, right, false);
                edit(value, left, right, true);
                for (int p = left + 1; p < right; p++) {
                    protect(value, p, p, false, "insideBack");
                    protect(value, p, p, true, "insideNext");
                    protect(value, left, p, false, "insideEnd");
                    protect(value, right, p, true, "insideReversed");
                }
            }
        }
        for (String value : new String[]{"a\ud800", "\udfffz", "\udfff\ud800", "A\ud800B"}) {
            protect(value, value.length(), value.length(), false, "malformedBack");
            protect(value, 0, 0, true, "malformedNext");
        }
        System.out.println("vectors=" + cases + " calls=" + calls + " failures=" + failures);
        if (cases != 766 || !failures.isEmpty()) throw new AssertionError("Unicode editing");
    }
}
