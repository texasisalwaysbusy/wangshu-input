package org.wangshu.ime;

import android.os.Handler;
import android.os.Looper;
import android.view.inputmethod.InputConnection;
import java.util.List;
import java.util.function.BooleanSupplier;

/** Real request/accept/undo, synthetic editor and deterministic main callbacks. */
public final class AssociationUndoChecks {
    enum Scenario {
        QUIET, SOURCE_ACK, SYNC_ACK, SAMPLE_ACK, POST_ACK,
        INSERT_AWAY_BACK, SAMPLE_AWAY_BACK, SAMPLE_REPEAT, SAMPLE_RANGE, SAMPLE_COMPOSING,
        SAMPLE_CLEAR, POST_AWAY_BACK, POST_REPEAT, POST_REPEAT_BACK, POST_COMPOSING,
        UNDO_READ_REPEAT, UNDO_CHECK_REPEAT;

        boolean healthy() {
            return this == QUIET || this == SOURCE_ACK || this == SYNC_ACK || this == SAMPLE_ACK || this == POST_ACK;
        }
    }

    enum Window { VISIBLE, QUERY, FIRST_READ, HIDE, SECOND_READ }

    static final class Editor implements PersonalPhraseAssociation.Host, AutoCloseable {
        final InputConnection owner = new InputConnection() {};
        final PersonalPhraseAssociation controller = new PersonalPhraseAssociation(this);
        final boolean numeric;
        final Scenario scenario;
        final String prefix, suffix, tail;
        String text;
        int caret, writes, deletes;
        boolean sampled, undoing, fired;
        Window window;
        boolean conflict;
        int reads;

        // The host sends a duplicate notification and then returns the cached
        // snapshot. Both old and new offsets in the notification are equal.
        void echo(Window point) {
            if (window != point || fired || Looper.myLooper() != Looper.getMainLooper()) return;
            int reported = conflict ? 0 : caret;
            fired = true;
            controller.selectionChanged(reported, reported, false, false);
        }
        PersonalPhraseAssociation.Display display;

        Editor(boolean numeric, Scenario scenario) {
            this.numeric = numeric;
            this.scenario = scenario;
            prefix = numeric ? "日期：2024" : "thank ";
            suffix = numeric ? "年" : "you";
            tail = numeric ? "2月29日" : "";
            text = prefix + tail;
            caret = prefix.length();
        }
        public boolean allowed() { return true; }
        public int session() { return 7; }
        public InputConnection connection() {
            echo(Window.QUERY);
            return owner;
        }
        public boolean localEnabled() { return numeric; }
        public boolean numericPanel() { return numeric; }
        public boolean savedEnabled() { return !numeric; }
        public PersonalPhraseSuggestions.Language language() {
            return numeric ? PersonalPhraseSuggestions.Language.CHINESE : PersonalPhraseSuggestions.Language.ENGLISH;
        }
        public long revision() { return 1; }
        public void show(PersonalPhraseAssociation.Display value) {
            display = value;
            if (value == null) echo(Window.HIDE);
        }
        public void unavailable() {}
        public PersonalPhraseAssociation.PhraseData phrases() {
            return new PersonalPhraseAssociation.PhraseData(1, List.of("thank you"));
        }
        public List<PersonalPhraseAssociation.Choice> localSuggestions(
                String left, String right, PersonalPhraseSuggestions.Language language, boolean numbers) {
            if (!numbers || !prefix.equals(left) || !tail.equals(right)) return List.of();
            return List.of(new PersonalPhraseAssociation.Choice(suffix, "数字续写", true));
        }
        void notifyAt(int start, int end, boolean composing, boolean moved) {
            caret = end;
            fired = true;
            controller.selectionChanged(start, end, composing, moved);
        }
        void awayBack(boolean moved, boolean reportReturn) {
            int anchor = caret;
            notifyAt(0, 0, false, moved);
            if (reportReturn) notifyAt(anchor, anchor, false, true);
            else caret = anchor;
        }
        public SplitSelection.Snapshot read(InputConnection from) {
            if (from != owner) throw new AssertionError("wrong input");
            if (window != null && writes == 0 && Looper.myLooper() == Looper.getMainLooper()) {
                if (++reads == 1) echo(Window.FIRST_READ);
                else if (reads == 2) echo(Window.SECOND_READ);
            }
            if (Looper.myLooper() == Looper.getMainLooper() && writes == 1 && deletes == 0) {
                if (undoing && scenario == Scenario.UNDO_READ_REPEAT && !fired) awayBack(false, false);
                else if (!sampled) {
                    sampled = true;
                    int pos = caret;
                    switch (scenario) {
                        case SAMPLE_ACK: notifyAt(pos, pos, false, true); break;
                        case SAMPLE_AWAY_BACK: awayBack(true, true); break;
                        case SAMPLE_REPEAT: awayBack(false, false); break;
                        case SAMPLE_RANGE:
                            notifyAt(0, pos, false, true);
                            notifyAt(pos, pos, false, true);
                            break;
                        case SAMPLE_COMPOSING:
                            notifyAt(pos, pos, true, false);
                            notifyAt(pos, pos, false, false);
                            break;
                        case SAMPLE_CLEAR: fired = true; controller.clear(); break;
                        default: break;
                    }
                }
            }
            return new SplitSelection.Snapshot(text, caret, caret);
        }
        boolean valid(InputConnection from, int token, SplitSelection.Snapshot snapshot, BooleanSupplier current) {
            return from == owner && token == session() && current.getAsBoolean() &&
                    SplitSelection.Snapshot.matches(snapshot, text, caret, caret);
        }
        public boolean insert(InputConnection from, int token, SplitSelection.Snapshot snapshot,
                              BooleanSupplier current, String value) {
            if (!valid(from, token, snapshot, current) || !suffix.equals(value)) return false;
            if (scenario == Scenario.SOURCE_ACK) notifyAt(caret, caret, false, false);
            if (!current.getAsBoolean()) return false;
            text = text.substring(0, caret) + value + text.substring(caret);
            caret += value.length();
            ++writes;
            if (scenario == Scenario.SYNC_ACK) notifyAt(caret, caret, false, true);
            if (scenario == Scenario.INSERT_AWAY_BACK) awayBack(true, true);
            // Real WangshuIme.writeDisplayedAction refreshes on a successful insert.
            controller.textEdited();
            return true;
        }
        public boolean retract(InputConnection from, int token, SplitSelection.Snapshot snapshot,
                               BooleanSupplier current, int units) {
            if (scenario == Scenario.UNDO_CHECK_REPEAT) awayBack(false, false);
            if (!valid(from, token, snapshot, current) || units != suffix.length()) return false;
            text = text.substring(0, caret - units) + text.substring(caret);
            caret -= units;
            ++deletes;
            return true;
        }
        void awaitDisplay() throws InterruptedException {
            controller.request();
            Handler.advance(120);
            long deadline = System.nanoTime() + 4_000_000_000L;
            while (display == null && System.nanoTime() < deadline) {
                Handler.pump();
                Thread.sleep(1);
            }
            if (display == null || !suffix.equals(display.suffix)) throw new AssertionError("missing candidate");
        }

        boolean checkWindow(Window point, boolean changed) throws InterruptedException {
            awaitDisplay();
            PersonalPhraseAssociation.Display old = display;
            conflict = changed;
            window = point;
            echo(Window.VISIBLE);
            controller.accept(old);
            boolean inserted = writes == 1 && text.equals(prefix + suffix + tail);
            Runnable once = controller.undoAction();
            if (once != null) {
                once.run();
                once.run();
            }
            boolean ok = fired && writes == (changed ? 0 : 1) && deletes == (changed ? 0 : 1)
                    && inserted == !changed && (once != null) == !changed && !controller.hasUndo()
                    && text.equals(prefix + tail) && caret == prefix.length();
            System.out.println("SOURCE " + (numeric ? "numeric " : "saved ") + point
                    + " conflict=" + changed + " writes=" + writes + " deletes=" + deletes
                    + " notified=" + fired + (ok ? " PASS" : " FAIL"));
            return ok;
        }

        boolean verify() throws InterruptedException {
            awaitDisplay();
            controller.accept(display);
            boolean inserted = writes == 1 && (prefix + suffix + tail).equals(text);
            Runnable ticket = controller.undoAction();
            switch (scenario) {
                case POST_ACK: notifyAt(caret, caret, false, false); break;
                case POST_AWAY_BACK: awayBack(true, true); break;
                case POST_REPEAT: awayBack(false, false); break;
                case POST_REPEAT_BACK: awayBack(false, true); break;
                case POST_COMPOSING:
                    notifyAt(caret, caret, true, false);
                    notifyAt(caret, caret, false, false);
                    break;
                default: break;
            }
            boolean armed = controller.hasUndo();
            undoing = true;
            if (ticket != null) {
                ticket.run();
                ticket.run();
            }
            boolean healthy = scenario.healthy();
            String expected = prefix + (healthy ? "" : suffix) + tail;
            boolean late = scenario == Scenario.UNDO_CHECK_REPEAT || scenario == Scenario.UNDO_READ_REPEAT;
            boolean ok = inserted && sampled && (fired || scenario == Scenario.QUIET)
                    && armed == (healthy || late) && !controller.hasUndo() && expected.equals(text)
                    && caret == expected.length() - tail.length() && deletes == (healthy ? 1 : 0);
            System.out.println("UNDO " + (numeric ? "numeric " : "saved ") + scenario
                    + " ticket=" + (ticket != null) + " beforeTap=" + armed + " deleted=" + deletes
                    + " final=[" + text + "] " + (ok ? "PASS" : "FAIL"));
            return ok;
        }
        public void close() { controller.close(); }
    }

    public static void main(String[] args) throws Exception {
        int failures = 0;
        for (boolean numbers : new boolean[] {false, true}) {
            for (Window point : Window.values()) {
                for (boolean changed : new boolean[] {false, true}) {
                    try (Editor editor = new Editor(numbers, Scenario.QUIET)) {
                        if (!editor.checkWindow(point, changed)) ++failures;
                    }
                }
            }
            for (Scenario scenario : Scenario.values()) {
                try (Editor editor = new Editor(numbers, scenario)) {
                    if (!editor.verify()) ++failures;
                }
            }
        }
        System.out.println("UNDO failures=" + failures);
        if (failures > 0) throw new AssertionError("unsafe or unavailable undo");
    }
}
