package org.wangshu.ime;

import java.util.ArrayDeque;

/** Distinguish an editor move from the caret feedback for our confirmed insertions. */
final class PreeditSelection {
    private static final int MAX_PENDING = 8;
    private final ArrayDeque<Insertion> pending = new ArrayDeque<>();
    private int start = -1, end = -1;
    private long externalRevision;
    long externalRevision() { return externalRevision; }

    private long latestNotice;
    private long lastConflict;
    private int reportedCaret = -1;
    private int reportedEnd = -1;
    private long lastSelectionConflict;

    long noticeRevision() { return latestNotice; }

    // A final snapshot cannot tell us whether the editor moved away and
    // returned. Keep the start of the latest uninterrupted run at one caret.
    long beginNotice(int start, int end, boolean changed) {
        if (reportedCaret != start || reportedEnd != end) lastSelectionConflict = latestNotice;
        if (reportedCaret != start) lastConflict = latestNotice;
        ++latestNotice;
        reportedCaret = start;
        reportedEnd = end;
        if (changed || start < 0 || end < 0) lastSelectionConflict = latestNotice;
        if (changed || start < 0 || start != end) lastConflict = latestNotice;
        return latestNotice;
    }

    // Displayed actions may replace a selection. A repeated report of the
    // same ordered endpoints is safe, including a reversed selection.
    boolean stableSelectionSince(long revision, int start, int end) {
        return revision == latestNotice || (revision >= lastSelectionConflict
                && reportedCaret == start && reportedEnd == end);
    }

    boolean stableCaretSince(long revision, int caret) {
        return revision == latestNotice
                || (revision >= lastConflict && reportedCaret == caret);
    }

    boolean isLatestNotice(long notice) { return latestNotice == notice; }

    private boolean publishing;

    boolean publishing() {
        return publishing;
    }

    boolean publish(java.util.function.BooleanSupplier write) {
        if (publishing) return false;
        publishing = true;
        try {
            return write.getAsBoolean();
        } finally {
            publishing = false;
        }
    }

    static final class Insertion {
        final int caret;
        Insertion(int caret) { this.caret = caret; }
    }

    void reset(int start, int end) {
        pending.clear();
        this.start = start;
        this.end = end;
    }

    Insertion expect(int utf16Units) {
        Insertion last = pending.peekLast();
        int left = last == null ? Math.min(start, end) : last.caret;
        if (left < 0 || utf16Units <= 0 || utf16Units > Integer.MAX_VALUE - left) return null;
        Insertion next = new Insertion(left + utf16Units);
        if (pending.size() == MAX_PENDING) pending.removeFirst();
        pending.addLast(next);
        return next;
    }

    void refused(Insertion insertion) {
        if (insertion != null) pending.removeLastOccurrence(insertion);
    }

    Insertion expectedInsertion(int newStart, int newEnd) {
        if (newStart != newEnd) return null;
        for (Insertion insertion : pending) {
            if (insertion.caret == newStart) return insertion;
        }
        return null;
    }

    boolean externalMove(int oldStart, int oldEnd, int newStart, int newEnd, boolean compareRemembered) {
        // Android may coalesce multiple notifications into the latest caret.
        Insertion matching = expectedInsertion(newStart, newEnd);
        // An endpoint alone cannot identify the insertion. If there is no
        // snapshot, a reported origin outside the pending path contradicts it.
        // Coalesced notifications can start at any earlier insertion boundary.
        if (matching != null && compareRemembered && oldStart >= 0 && oldEnd >= 0
                && (oldStart != newStart || oldEnd != newEnd)) {
            boolean known = oldStart == start && oldEnd == end;
            for (Insertion earlier : pending) {
                if (earlier == matching) break;
                if (oldStart == oldEnd && oldStart == earlier.caret) {
                    known = true;
                    break;
                }
            }
            if (!known) matching = null;
        }
        if (matching != null) {
            while (pending.removeFirst() != matching) { /* Consume through the acknowledged caret. */ }
        } else if (oldStart != newStart || oldEnd != newEnd ||
                   (compareRemembered && start >= 0 && end >= 0 && newStart >= 0 && newEnd >= 0 &&
                    (start != newStart || end != newEnd))) {
            ++externalRevision;
            reset(newStart, newEnd);
            return true;
        }
        start = newStart;
        end = newEnd;
        return false;
    }
}
