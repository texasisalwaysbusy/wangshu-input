package org.wangshu.ime;

import java.util.ArrayDeque;

/** Distinguish an editor move from the caret feedback for our confirmed insertions. */
final class PreeditSelection {
    private static final int MAX_PENDING = 8;
    private final ArrayDeque<Insertion> pending = new ArrayDeque<>();
    private int start = -1, end = -1;
    // Monotonic conflict mark for actions that are already in progress.
    // Matching echoes may be coalesced; no editor text is retained.
    private long writeRevision;

    // A cursor echo for an earlier insertion can also be a real move.
    // Keep the destination, never the editor's text or a write capability.
    private int disputed = -1;
    private boolean firstVisible;

    // A bounded query can establish ordered offsets without giving us
    // a complete document. Never use these as a deletion or undo origin.
    private int windowStart = -1, windowEnd = -1;

    boolean canSampleOpening() {
        return start == -1 && end == -1 && pending.isEmpty() && !publishing;
    }

    void rememberWindow(int a, int b, boolean beforePreedit) {
        if (!canSampleOpening() || a < 0 || b < 0) return;
        windowStart = a;
        windowEnd = b;
        // A window observed after preedit starts is not an earlier
        // acknowledgement. A first report during confirmation still
        // retires the action; a fresh gesture may check these offsets.
        if (beforePreedit) {
            openingStart = a;
            openingEnd = b;
        }
        awaitingOpening = false;
    }

    boolean needsWindow() { return windowStart >= 0 && disputed < 0; }

    void armFirstPosition() {
        firstVisible = !publishing && pending.isEmpty() && start >= 0 && end >= 0;
    }

    private void observeEarlier(int a, int b) {
        Insertion tail = pending.peekLast();
        if (publishing || tail == null || (a == tail.caret && b == tail.caret)) return;
        if (sameReportedPosition(a, b) || expectedInsertion(a, b) != null) disputed = tail.caret;
    }

    boolean needsReadback() { return disputed >= 0 || firstVisible || needsWindow(); }
    boolean earlierReport() { return disputed >= 0; }
    int wantedStart() { return disputed >= 0 ? disputed : needsWindow() ? windowStart : start; }
    int wantedEnd() { return disputed >= 0 ? disputed : needsWindow() ? windowEnd : end; }

    void checkedPosition(boolean consistent) {
        windowStart = windowEnd = -1;
        firstVisible = false;
        disputed = -1;
        if (!consistent) {
            ++writeRevision;
            reset(-1, -1);
        }
    }

    // Only opt-in, same-thread editors have a synchronous revision. Poll
    // their local marker at both ends of the existing write guards, without
    // querying text or treating an unrelated field as a source of authority.
    private java.util.function.Supplier<java.util.function.BooleanSupplier> fieldClock;
    private java.util.function.BooleanSupplier fieldUnchanged;

    void watchField(java.util.function.Supplier<java.util.function.BooleanSupplier> source) {
        fieldClock = source;
        fieldUnchanged = source == null ? null : source.get();
    }

    long writeRevision() {
        if (fieldUnchanged != null && !fieldUnchanged.getAsBoolean()) {
            ++writeRevision;
            fieldUnchanged = fieldClock.get();
        }
        return writeRevision;
    }

    // An opening hint can corroborate a later identical report. It must
    // never become a deletion origin or an acknowledgement of our typing.
    private boolean awaitingOpening;
    private int openingStart = -1, openingEnd = -1;

    boolean needsOpeningPosition() {
        return openingStart < 0 && canSampleOpening();
    }

    void requestOpeningPosition() { awaitingOpening = needsOpeningPosition(); }

    void stopOpeningRequest() { awaitingOpening = false; }

    void forgetOpening() {
        awaitingOpening = false;
        openingStart = openingEnd = -1;
    }

    private boolean sameReportedPosition(int a, int b) {
        return a >= 0 && b >= 0 && ((a == start && b == end)
                || (start == -1 && end == -1 && a == openingStart && b == openingEnd));
    }

    boolean repeatedPosition(int a, int b) {
        return !publishing && pending.isEmpty() && sameReportedPosition(a, b);
    }

    // The candidate can be confirmed by a later gesture. Freeze the
    // original field receipt independently of the per-key clock. Only
    // numeric endpoints are needed to corroborate later anchor reports.
    private long preeditConflict;
    private int observedStart = -1, observedEnd = -1;

    java.util.function.BooleanSupplier holdPreedit(int a, int b) {
        observedStart = a;
        observedEnd = b;
        // A complete snapshot may become available only after the initial
        // connection. Corroborate a stationary report while preserving the
        // distinction between a position hint and an insertion origin.
        if (a >= 0 && b >= 0 && needsOpeningPosition()) {
            openingStart = a;
            openingEnd = b;
        }
        long captured = ++preeditConflict;
        java.util.function.BooleanSupplier local = fieldClock == null ? null : fieldClock.get();
        return () -> captured == preeditConflict && (local == null || local.getAsBoolean());
    }

    boolean writeAnchor(int a, int b) {
        if (a == -1 && b == -1) return false;
        observeEarlier(a, b);
        boolean known = start >= 0 && end >= 0;
        boolean first = awaitingOpening && needsOpeningPosition();
        awaitingOpening = false;
        boolean unexpected = !sameReportedPosition(a, b) && expectedInsertion(a, b) == null;
        if (observedStart >= 0 && observedEnd >= 0
                ? a != observedStart || b != observedEnd : unexpected) ++preeditConflict;
        if (unexpected) {
            // An incompatible anchor invalidates an older insertion trail,
            // including the old origin used by delayed deletion feedback.
            ++writeRevision;
            reset(-1, -1);
        }
        if ((first || (known && unexpected)) && a >= 0 && b >= 0) {
            // Only corroborate an identical later report. Never grant an
            // insertion acknowledgement or deletion origin from an anchor.
            openingStart = a;
            openingEnd = b;
        }
        return unexpected;
    }

    private boolean followsPath(int a, int b, Insertion destination) {
        if (a == start && b == end) return true;
        if (a != b) return false;
        for (Insertion point : pending) {
            if (point == destination) break;
            if (point.caret == a) return true;
        }
        return false;
    }

    private long externalRevision;
    long externalRevision() { return externalRevision; }

    // Preserve only whether this stationary notice matched the ordered
    // opening anchor. The caller must still verify the live endpoints.
    private long corroboratedNotice = -1;

    boolean corroboratedOpeningSince(long previous) {
        return latestNotice > previous && latestNotice == corroboratedNotice;
    }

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
        corroboratedNotice = !changed && start == openingStart && end == openingEnd
                && repeatedPosition(start, end) ? latestNotice : -1;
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

    // Cursor anchors and selection callbacks may be delivered independently.
    // Keep the last uninterrupted caret run, without retaining text or geometry.
    private long voiceAnchorRevision, lastVoiceConflict;
    private int voiceAnchorCaret = -1;

    long voiceAnchorRevision() { return voiceAnchorRevision; }

    // A composing indication can precede the first voice snapshot. It is
    // scoped to one input session and never establishes write permission.
    private int voiceCompositionSession;
    private boolean voiceCompositionActive;
    private long compositionRevision;

    // A begin/end pair delivered in one host lookup still retires an older action.
    long compositionRevision() { return compositionRevision; }

    void voiceComposition(int session, boolean active) {
        if (active) forgetOpening();
        if (active || voiceComposition(session)) ++compositionRevision;
        voiceCompositionSession = session;
        voiceCompositionActive = active;
    }

    boolean voiceComposition(int session) {
        return voiceCompositionActive && session == voiceCompositionSession;
    }

    void observeVoiceAnchor(int start, int end, int composingStart) {
        if (start == -1 && end == -1 && composingStart < 0) return;
        if (voiceAnchorCaret != start) lastVoiceConflict = voiceAnchorRevision;
        ++voiceAnchorRevision;
        voiceAnchorCaret = start;
        if (start < 0 || start != end || composingStart >= 0) {
            lastVoiceConflict = voiceAnchorRevision;
        }
    }

    boolean stableVoiceAnchorSince(long revision, int caret) {
        return revision == voiceAnchorRevision
                || (revision >= lastVoiceConflict && voiceAnchorCaret == caret);
    }

    // While an ordinary voice insertion is in flight its selection echo
    // can precede commitText returning. Retain the original offset only.
    private int voiceOrigin = -1;

    void voiceOrigin(int origin) { voiceOrigin = origin; }
    int voiceOrigin() { return voiceOrigin; }

    private boolean publishing;

    boolean publishing() {
        return publishing;
    }

    boolean publish(java.util.function.BooleanSupplier write) {
        if (publishing) return false;
        publishing = true;
        try {
            java.util.function.BooleanSupplier before = fieldUnchanged;
            boolean accepted = write.getAsBoolean();
            // A successful prefix changes the field. Its suffix still has to
            // prove the exact prefix document and caret via bindEntrySuffix.
            if (accepted && before != null && before == fieldUnchanged) {
                fieldUnchanged = fieldClock.get();
            }
            return accepted;
        } finally {
            publishing = false;
        }
    }

    static final class Insertion {
        final int caret;
        Insertion(int caret) { this.caret = caret; }
    }

    void reset(int start, int end) {
        corroboratedNotice = -1;
        windowStart = windowEnd = -1;
        firstVisible = false;
        disputed = -1;
        forgetOpening();
        pending.clear();
        this.start = start;
        this.end = end;
    }

    Insertion expect(int utf16Units) {
        windowStart = windowEnd = -1;
        firstVisible = false;
        disputed = -1;
        forgetOpening();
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

    // Freeze only positions known before DOWN. A delayed selection notice
    // may combine several accepted inserts, but it must end at the most
    // recent caret. Do not grant credit to a later insert or a failed one.
    java.util.function.BiPredicate<Integer, Integer> insertionOrigins(int caret) {
        Insertion last = pending.peekLast();
        if (publishing || start < 0 || end < 0 || last == null || last.caret != caret) return null;
        int initialStart = start, initialEnd = end;
        int[] intermediate = new int[pending.size() - 1];
        int i = 0;
        for (Insertion point : pending) {
            if (point != last) intermediate[i++] = point.caret;
        }
        return (a, b) -> {
            if (a == initialStart && b == initialEnd) return true;
            for (int value : intermediate) if (a == value && b == value) return true;
            return false;
        };
    }

    Insertion expectedInsertion(int newStart, int newEnd) {
        if (newStart != newEnd) return null;
        for (Insertion insertion : pending) {
            if (insertion.caret == newStart) return insertion;
        }
        return null;
    }

    // Before discarding a newer preedit, distinguish an older insertion
    // echo from an unrelated selection. Both the path and its final caret
    // have to agree with the captured snapshot.
    boolean earlierInsertion(int oldStart, int oldEnd, int newStart, int newEnd,
                             int snapshotStart, int snapshotEnd) {
        Insertion tail = pending.peekLast();
        if (tail == null || snapshotStart != snapshotEnd || tail.caret != snapshotStart) return false;
        Insertion matching = expectedInsertion(newStart, newEnd);
        return matching != null && ((oldStart == newStart && oldEnd == newEnd)
                || followsPath(oldStart, oldEnd, matching));
    }

    boolean externalMove(int oldStart, int oldEnd, int newStart, int newEnd, boolean compareRemembered) {
        // Android may coalesce multiple notifications into the latest caret.
        Insertion matching = expectedInsertion(newStart, newEnd);
        // An endpoint alone cannot identify the insertion. If there is no
        // snapshot, a reported origin outside the pending path contradicts it.
        // Coalesced notifications can start at any earlier insertion boundary.
        boolean moved = oldStart != newStart || oldEnd != newEnd;
        boolean foreignOrigin = matching != null && moved && !followsPath(oldStart, oldEnd, matching);
        observeEarlier(newStart, newEnd);
        boolean repeated = sameReportedPosition(newStart, newEnd);
        boolean contradicted = openingStart >= 0 && !repeated;
        forgetOpening();
        if (newStart < 0 || newEnd < 0 || foreignOrigin ||
                (matching == null && (moved || !repeated))) {
            ++writeRevision;
        }
        if (foreignOrigin && compareRemembered && oldStart >= 0 && oldEnd >= 0) matching = null;
        if (matching != null) {
            while (pending.removeFirst() != matching) { /* Consume through the acknowledged caret. */ }
        } else if (oldStart != newStart || oldEnd != newEnd ||
                   (compareRemembered && contradicted) ||
                   (compareRemembered && start >= 0 && end >= 0 && newStart >= 0 && newEnd >= 0 &&
                    (start != newStart || end != newEnd))) {
            ++externalRevision;
            reset(newStart, newEnd);
            return true;
        }
        // A stationary notice may be the first report of a different
        // selection. Do not extend the displaced insertion chain from it.
        if (matching == null && !repeated) pending.clear();
        start = newStart;
        end = newEnd;
        return false;
    }
}
