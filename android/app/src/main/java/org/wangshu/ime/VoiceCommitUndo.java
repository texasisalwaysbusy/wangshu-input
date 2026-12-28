package org.wangshu.ime;

import java.util.function.BooleanSupplier;
import java.util.function.IntPredicate;
import java.util.function.Supplier;

/** One acknowledged voice insertion, observed at a collapsed caret. */
final class VoiceCommitUndo {
    enum Result { RESTORED, REJECTED, UNCERTAIN }

    // The full extracted document and the editor's local window can disagree.
    // Use one whole code point on either side of a confirmed, collapsed caret.
    // At the document edges still request one unit to detect newly added text.
    static final class InsertionPoint {
        private final String text;
        private final int caret;
        private final int left;
        private final int right;

        private final int leftRead;
        private final int rightRead;

        InsertionPoint(SplitSelection.Snapshot expected) {
            text = expected.text;
            caret = expected.start;
            left = caret == 0 ? 0 : Character.charCount(text.codePointBefore(caret));
            right = caret == text.length() ? 0 : Character.charCount(text.codePointAt(caret));
            leftRead = independentWidth(text, caret, true, probeLimit(text, caret, true));
            rightRead = independentWidth(text, caret, false, probeLimit(text, caret, false));
        }

        int before() { return Math.max(1, left); }
        int after() { return Math.max(1, right); }
        int leftRequest() { return leftRead; }
        int rightRequest() { return rightRead; }

        boolean matchesLeft(CharSequence value) {
            int count = Math.min(caret, leftRead);
            return matchesWindow(text, value, caret - count, count);
        }

        boolean matchesRight(CharSequence value) {
            return matchesWindow(text, value, caret, Math.min(rightRead, text.length() - caret));
        }

        boolean matchesPosition(CharSequence value, int start, int end, int offset) {
            return start == left && end == left
                    && (offset == -1 || offset == caret - left)
                    && matchesWindow(text, value, caret - left, left + right);
        }
    }

    private final SplitSelection.Snapshot before;
    private final SplitSelection.Snapshot after;
    private final Object editor;
    private final long session;
    final String receipt;
    private boolean consumed;
    private final int left;
    private final int right;
    private final boolean unique;
    private static final int CONTEXT_LIMIT = 8;

    // When two carets share the whole short window, the next character
    // may distinguish them. Bound the extra lookahead to one whole code
    // point. This is a ceiling, not a request for more text in every field.
    private static int probeLimit(String text, int caret, boolean preceding) {
        int edge = CONTEXT_LIMIT + 1;
        int i = preceding ? caret - edge : caret + edge - 1;
        if (i < 0 || i >= text.length()) return edge;
        char unit = text.charAt(i);
        boolean split = preceding ? Character.isLowSurrogate(unit) : Character.isHighSurrogate(unit);
        return split ? edge + 1 : edge;
    }

    private final int finalLeft;
    private final int finalRight;

    VoiceCommitUndo(SplitSelection.Snapshot before, SplitSelection.Snapshot after) {
        this(before, after, null, -1);
    }

    VoiceCommitUndo(SplitSelection.Snapshot before, SplitSelection.Snapshot after, Object editor, long session) {
        this(before, after, editor, session, null);
    }

    VoiceCommitUndo(SplitSelection.Snapshot before, SplitSelection.Snapshot after,
                    Object editor, long session, String receipt) {
        this.receipt = receipt;
        this.before = before;
        this.after = after;
        this.editor = editor;
        this.session = session;
        // Keep the original admission rule, including for missing editor offsets.
        // Only a later ordinary undo may need a more discriminating last read.
        String text = after.text;
        left = after.start == 0 ? 0 : Character.charCount(text.codePointBefore(after.start));
        right = after.end == text.length() ? 0 : Character.charCount(text.codePointAt(after.end));
        int from = after.start - left;
        String anchor = text.substring(from, after.end + right);
        unique = !anchor.isEmpty() && text.indexOf(anchor) == from && text.lastIndexOf(anchor) == from;

        // Keep the receipt path and eligibility for unknown offsets unchanged.
        // The final left read may include a prefix of the original document,
        // but the requested deletion always covers exactly the insertion.
        // A unique suffix identifies a position in the previous snapshot.
        // It cannot tell whether somebody has since edited the start of this
        // insertion. Include every unit at risk in the existing final read.
        finalLeft = receipt == null
                ? Math.max(after.start - before.start, independentWidth(text, after.start, true, CONTEXT_LIMIT))
                : left;
        finalRight = receipt == null ? independentWidth(text, after.end, false,
                probeLimit(text, after.end, false)) : right;
    }

    // One side of a live position can come from an older editor cache. Find
    // the shortest useful probe for each side independently. Do not request
    // extra text when all longer windows would agree at that alternative.
    private static int independentWidth(String text, int caret, boolean preceding, int limit) {
        int available = preceding ? caret : text.length() - caret;
        if (available == 0) return 1;
        int first = preceding ? text.codePointBefore(caret) : text.codePointAt(caret);
        int units = Character.charCount(first);
        int width = units;
        for (int match = text.indexOf(first); match >= 0; match = text.indexOf(first, match + units)) {
            int other = preceding ? match + units : match;
            if (other == caret) continue;
            int remaining = preceding ? other : text.length() - other;
            int a = preceding ? caret - width : caret;
            int b = preceding ? other - width : other;
            if (remaining < width || !text.regionMatches(a, text, b, width)) continue;
            for (int n = width; n < limit;) {
                // Confirm a true document boundary with one additional unit.
                if (n == available) return n + 1;
                int value = preceding ? text.codePointBefore(caret - n) : text.codePointAt(caret + n);
                int next = n + Character.charCount(value);
                if (next > limit) break;
                if (remaining == n || value != (preceding
                        ? text.codePointBefore(other - n) : text.codePointAt(other + n))) {
                    width = next;
                    break;
                }
                n = next;
            }
            if (width == limit) break;
        }
        return width;
    }

    SplitSelection.Snapshot insertedDocument() { return after; }

    int leftRequest() { return left; }

    // At document end a request for zero cannot distinguish a later caret.
    int rightRequest() { return Math.max(1, right); }

    int finalLeftRequest() { return finalLeft; }

    int finalRightRequest() { return Math.max(1, finalRight); }

    boolean finalLeftMatches(CharSequence text) {
        int expected = Math.min(finalLeft, after.start);
        return matchesWindow(text, after.start - expected, expected);
    }

    boolean finalRightMatches(CharSequence text) {
        int expected = Math.min(finalRight, after.text.length() - after.end);
        return matchesWindow(text, after.end, expected);
    }

    boolean unambiguous() { return unique; }

    private boolean matchesWindow(CharSequence text, int offset, int length) {
        return matchesWindow(after.text, text, offset, length);
    }

    private static boolean matchesWindow(String expected, CharSequence text, int offset, int length) {
        if (text == null || text.length() != length) return false;
        for (int i = 0; i < length; ++i) {
            if (text.charAt(i) != expected.charAt(offset + i)) return false;
        }
        return true;
    }

    boolean leftMatches(CharSequence text) {
        return matchesWindow(text, after.start - left, left);
    }

    boolean rightMatches(CharSequence text) {
        return matchesWindow(text, after.end, right);
    }

    int positionWidth(boolean finalRead) {
        return finalRead && receipt == null ? Math.max(left, after.start - before.start) : left;
    }

    boolean samePosition(CharSequence text, int start, int end, int offset, boolean finalRead) {
        int width = positionWidth(finalRead);
        if (start != width || end != width) return false;
        int from = after.start - width;
        // An unknown offset requires an independent editor receipt or a unique anchor.
        if (offset == -1 ? (receipt == null && !unique) : offset != from) return false;
        return matchesWindow(text, from, width + right);
    }

    boolean belongsTo(Object connection, long input) {
        return editor != null && editor == connection && session == input;
    }

    // An acknowledgement may report the original insertion or repeat the
    // destination. A different origin is evidence of an intervening change.
    static boolean compatibleOrigin(int origin, int destination, int start, int end) {
        return start == end && (start == -1 || start == origin || start == destination);
    }

    boolean acceptsNotice(int oldStart, int oldEnd, int start, int end) {
        return atCaret(start, end) && (receipt != null
                || compatibleOrigin(before.start, after.start, oldStart, oldEnd));
    }

    boolean atCaret(int start, int end) {
        return start == after.start && end == after.end;
    }

    // Limit the destructive operation to its live UI dispatch. A synchronous
    // editor lookup can reenter the UI or outlive the click's time budget.
    private BooleanSupplier dispatchGuard;

    void dispatch(BooleanSupplier guard, Runnable action) {
        if (consumed || dispatchGuard != null) return;
        dispatchGuard = guard;
        try {
            if (guard.getAsBoolean()) action.run();
        } finally {
            dispatchGuard = null;
        }
    }

    boolean dispatchCurrent() {
        return dispatchGuard == null || dispatchGuard.getAsBoolean();
    }

    Result restore(BooleanSupplier owned, Supplier<SplitSelection.Snapshot> read, IntPredicate delete) {
        if (consumed) return Result.REJECTED;
        consumed = true;
        boolean attempted = false;
        try {
            if (!owned.getAsBoolean() || !matches(after, read.get()) || !owned.getAsBoolean()) {
                return Result.REJECTED;
            }
            attempted = true;
            if (!delete.test(after.start - before.start)) return Result.UNCERTAIN;
            if (!owned.getAsBoolean() || !matches(before, read.get()) || !owned.getAsBoolean()) {
                return Result.UNCERTAIN;
            }
            return Result.RESTORED;
        } catch (RuntimeException failure) {
            return attempted ? Result.UNCERTAIN : Result.REJECTED;
        }
    }

    private static boolean matches(SplitSelection.Snapshot expected, SplitSelection.Snapshot actual) {
        return actual != null && expected.text.equals(actual.text)
                && expected.start == actual.start && expected.end == actual.end;
    }
}
