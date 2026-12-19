package org.wangshu.ime;

import java.util.function.BooleanSupplier;
import java.util.function.IntPredicate;
import java.util.function.Supplier;

/** One acknowledged voice insertion, observed at a collapsed caret. */
final class VoiceCommitUndo {
    enum Result { RESTORED, REJECTED, UNCERTAIN }

    private final SplitSelection.Snapshot before;
    private final SplitSelection.Snapshot after;
    private final Object editor;
    private final long session;
    final String receipt;
    private boolean consumed;
    private final int left;
    private final int right;
    private final boolean unique;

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
        // Never widen a query to disambiguate repeated text. Choose complete code
        // points from the acknowledged snapshot, then test uniqueness locally.
        String text = after.text;
        left = after.start == 0 ? 0 : Character.charCount(text.codePointBefore(after.start));
        right = after.end == text.length() ? 0 : Character.charCount(text.codePointAt(after.end));
        int from = after.start - left;
        String anchor = text.substring(from, after.end + right);
        unique = !anchor.isEmpty() && text.indexOf(anchor) == from && text.lastIndexOf(anchor) == from;
    }

    SplitSelection.Snapshot insertedDocument() { return after; }

    int leftRequest() { return left; }

    // At document end a request for zero cannot distinguish a later caret.
    int rightRequest() { return Math.max(1, right); }

    boolean unambiguous() { return unique; }

    private boolean matchesWindow(CharSequence text, int offset, int length) {
        if (text == null || text.length() != length) return false;
        for (int i = 0; i < length; ++i) {
            if (text.charAt(i) != after.text.charAt(offset + i)) return false;
        }
        return true;
    }

    boolean leftMatches(CharSequence text) {
        return matchesWindow(text, after.start - left, left);
    }

    boolean rightMatches(CharSequence text) {
        return matchesWindow(text, after.end, right);
    }

    boolean samePosition(CharSequence text, int start, int end, int offset) {
        if (start != left || end != left) return false;
        int from = after.start - left;
        // An unknown offset requires an independent editor receipt or a unique anchor.
        if (offset == -1 ? (receipt == null && !unique) : offset != from) return false;
        return matchesWindow(text, from, left + right);
    }

    boolean belongsTo(Object connection, long input) {
        return editor != null && editor == connection && session == input;
    }

    boolean atCaret(int start, int end) {
        return start == after.start && end == after.end;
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
