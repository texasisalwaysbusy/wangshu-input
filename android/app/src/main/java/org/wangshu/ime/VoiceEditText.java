package org.wangshu.ime;

import android.content.Context;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.Editable;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;
import android.widget.EditText;

/** Checks one voice action inside the focused editor, on the view thread. */
final class VoiceEditText extends EditText {
    private Link active;
    private long revision;
    private long selectionChanges;
    private int claimingCaret = -1;
    private long lastChange;
    private int observedStart = -1;
    private int observedEnd = -1;
    private int changedStart, removed, inserted;
    private String receipt;
    private int begin;
    private int end;

    VoiceEditText(Context context) {
        super(context);
    }

    private void forget() {
        if (active != null) VoiceEditChannel.fieldChanged(active.key);
        revision++;
        lastChange = SystemClock.elapsedRealtimeNanos();
        receipt = null;
    }

    @Override protected void onTextChanged(CharSequence s, int start, int before, int count) {
        forget();
        changedStart = start;
        removed = before;
        inserted = count;
        super.onTextChanged(s, start, before, count);
    }

    @Override protected void onSelectionChanged(int start, int finish) {
        boolean moved = start != observedStart || finish != observedEnd;
        if ((receipt != null && (start != end || finish != end))
                || (claimingCaret >= 0 && (start != claimingCaret || finish != claimingCaret))) {
            forget();
        } else if (moved && active != null) {
            VoiceEditChannel.fieldChanged(active.key);
        }
        // Duplicate reports of the original caret can arrive after the IME
        // sent a command. A trip away and back must still retire that command.
        if (moved) {
            selectionChanges++;
            observedStart = start;
            observedEnd = finish;
            if (receipt == null) lastChange = SystemClock.elapsedRealtimeNanos();
        }
        super.onSelectionChanged(start, finish);
    }

    @Override public void setEnabled(boolean enabled) {
        if (!enabled) forget();
        super.setEnabled(enabled);
    }

    @Override protected void onVisibilityChanged(View changedView, int visibility) {
        if (visibility != View.VISIBLE) forget();
        super.onVisibilityChanged(changedView, visibility);
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        if (visibility != View.VISIBLE) forget();
        super.onWindowVisibilityChanged(visibility);
    }

    @Override protected void onFocusChanged(boolean focused, int direction, Rect previous) {
        if (!focused) forget();
        super.onFocusChanged(focused, direction, previous);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        if (!focused) forget();
        super.onWindowFocusChanged(focused);
    }

    private void retireLink() {
        if (active != null) VoiceEditChannel.retireField(active.key);
        active = null;
        forget();
    }

    @Override protected void onDetachedFromWindow() {
        retireLink();
        super.onDetachedFromWindow();
    }

    @Override public InputConnection onCreateInputConnection(EditorInfo info) {
        retireLink();
        InputConnection raw = super.onCreateInputConnection(info);
        if (raw == null) return null;
        observedStart = getSelectionStart();
        observedEnd = getSelectionEnd();
        String key = VoiceEditChannel.open(info);
        active = Build.VERSION.SDK_INT >= 33 ? new ModernLink(raw, key) : new Link(raw, key);
        VoiceEditChannel.attach(key, active);
        return active;
    }

    private class Link extends InputConnectionWrapper implements VoiceEditChannel.Writer {
        final String key;

        Link(InputConnection target, String key) {
            super(target, false);
            this.key = key;
        }

        private boolean live(Editable value, int caret) {
            return live(value, caret, caret);
        }

        private boolean live(Editable value, int anchor, int caret) {
            return active == this && hasFocus() && hasWindowFocus() && isAttachedToWindow()
                    && isEnabled() && isShown() && getWindowVisibility() == View.VISIBLE
                    && value != null && value == getText()
                    && getSelectionStart() == anchor && getSelectionEnd() == caret
                    && BaseInputConnection.getComposingSpanStart(value) < 0
                    && BaseInputConnection.getComposingSpanEnd(value) < 0;
        }

        @Override public boolean acceptsTyping() { return true; }

        @Override public boolean typeHere(String value) {
            Editable content = getText();
            int a = getSelectionStart(), b = getSelectionEnd();
            if (value == null || value.isEmpty() || claimingCaret >= 0 || a < 0 || b < 0
                    || !live(content, a, b) || !boundary(content, a) || !boundary(content, b)) return false;
            // Use the view's own connection for filters and cursor semantics.
            // Preserve the receipt logic below before attempting any suffix.
            return super.commitText(value, 1);
        }

        // Observe the ordinary commit. Do not read the selected text, send
        // another edit, restore a caret or retain this receipt past the key.
        @Override public java.util.function.BooleanSupplier observePrefix(String prefix) {
            Editable content = getText();
            int anchor = getSelectionStart(), caret = getSelectionEnd();
            int from = Math.min(anchor, caret), to = Math.max(anchor, caret);
            if (from < 0 || !live(content, anchor, caret) || to > content.length())
                return () -> false;
            int after = from + prefix.length();
            int expected = content.length() - (to - from) + prefix.length();
            long before = revision, moves = selectionChanges;
            return () -> {
                if (!live(content, after) || revision != before + 1
                        || selectionChanges - moves > 1 || changedStart != from
                        || removed != to - from || inserted != prefix.length()
                        || content.length() != expected || after > expected) return false;
                for (int i = 0; i < prefix.length(); ++i) {
                    if (content.charAt(from + i) != prefix.charAt(i)) return false;
                }
                return revision == before + 1 && selectionChanges - moves <= 1;
            };
        }

        private boolean boundary(CharSequence text, int index) {
            return index >= 0 && index <= text.length() && (index == 0 || index == text.length()
                    || !Character.isSurrogatePair(text.charAt(index - 1), text.charAt(index)));
        }

        // The caller owns the grapheme/undo policy. Never select text as a
        // staging operation or move the caret to compensate for a rejected edit.
        @Override public boolean replace(String expected, int anchor, int caret, int from, int to,
                                         String value, int after,
                                         java.util.function.BooleanSupplier current) {
            if (expected == null || value == null || expected.length() > 100000
                    || from > to || !boundary(expected, from) || !boundary(expected, to)
                    || !boundary(expected, anchor) || !boundary(expected, caret)
                    || value.length() > 100000 - (expected.length() - (to - from))
                    || after < 0 || after > expected.length() - (to - from) + value.length()
                    || claimingCaret >= 0 || !current.getAsBoolean()) return false;
            Editable content = getText();
            if (!live(content, anchor, caret) || !expected.contentEquals(content)) return false;
            long version = revision;
            if (!current.getAsBoolean() || !live(content, anchor, caret)
                    || !expected.contentEquals(content) || revision != version) return false;
            forget();
            long before = revision;
            long selectionBefore = selectionChanges;
            content.replace(from, to, value);
            if (revision != before + 1 || changedStart != from || removed != to - from
                    || inserted != value.length() || !matchesEdit(content, expected, from, to, value))
                return false;
            // Synchronous listeners can move the caret away and back before
            // replace returns. Only one transition belongs to this edit.
            // Duplicate callbacks at the same range do not count as moves.
            if (live(content, after)) {
                return revision == before + 1 && selectionChanges - selectionBefore <= 1;
            }
            // Replacing an existing selection can leave the inserted text
            // selected. Only collapse that exact directed selection, after a
            // verified edit. Never restore a caret on a rejected operation.
            if (anchor == caret || value.isEmpty() || after != from + value.length()
                    || from != Math.min(anchor, caret) || to != Math.max(anchor, caret)
                    || !live(content, anchor < caret ? from : after, anchor < caret ? after : from)
                    || revision != before + 1 || selectionChanges - selectionBefore > 1)
                return false;
            long beforeCollapse = selectionChanges;
            VoiceEditText.this.setSelection(after);
            return live(content, after) && matchesEdit(content, expected, from, to, value)
                    && revision == before + 1 && selectionChanges - beforeCollapse <= 1;
        }

        @Override public boolean setComposingText(CharSequence value, int position) {
            if (active == this) forget();
            return super.setComposingText(value, position);
        }

        @Override public boolean setComposingRegion(int start, int end) {
            if (active == this) forget();
            return super.setComposingRegion(start, end);
        }

        @Override public void closeConnection() {
            if (active == this) retireLink();
            super.closeConnection();
        }

        // Check the actual replacement and both untouched sides without
        // copying the entire field. Offsets and callback counts are UTF-16.
        private boolean matchesEdit(Editable content, String original, int from, int to, String value) {
            int delta = value.length() - (to - from);
            if (content.length() != original.length() + delta) return false;
            for (int i = 0; i < from; i++) {
                if (content.charAt(i) != original.charAt(i)) return false;
            }
            for (int i = 0; i < value.length(); i++) {
                if (content.charAt(from + i) != value.charAt(i)) return false;
            }
            for (int i = to; i < original.length(); i++) {
                if (content.charAt(i + delta) != original.charAt(i)) return false;
            }
            return true;
        }

        private boolean completed(VoiceEditChannel.Operation op, Editable content, long before,
                                  int from, int to, String value) {
            return op.completed(() -> revision == before + 1 && live(content, from + value.length())
                    && changedStart == from && removed == to - from && inserted == value.length()
                    && matchesEdit(content, op.expected.text, from, to, value));
        }

        // A local owner check can reenter the view. Keep the version from
        // before the check, including focus changes and transient selections.
        // No further owner callback is needed before mutating the field.
        private boolean claimAt(VoiceEditChannel.Operation op, Editable content, int caret) {
            if (claimingCaret >= 0 || !live(content, caret)) return false;
            long before = revision;
            claimingCaret = caret;
            try {
                return op.claim(content, caret) && live(content, caret)
                        && op.expected.text.contentEquals(content) && revision == before;
            } finally {
                claimingCaret = -1;
            }
        }

        private boolean insert(VoiceEditChannel.Operation op) {
            Editable content = getText();
            int start = getSelectionStart();
            String plain = op.text;
            if (!VoiceEditChannel.matches(op.tag, key, start, lastChange) || !live(content, start)
                    || plain.isEmpty() || plain.length() > 32768 - content.length()
                    || !claimAt(op, content, start)) return false;
            forget();
            long before = revision;
            if (!super.commitText(plain, 1) || !completed(op, content, before, start, start, plain)) {
                return false;
            }
            begin = start;
            end = start + plain.length();
            receipt = op.tag;
            return true;
        }

        @Override public boolean performPrivateCommand(String action, Bundle args) {
            if (!VoiceEditChannel.UNDO.equals(action) && !VoiceEditChannel.INSERT.equals(action))
                return super.performPrivateCommand(action, args);
            VoiceEditChannel.Operation op = VoiceEditChannel.receive(action, args);
            if (active != this || op == null) return false;
            if (op.text != null) return insert(op);
            if (!op.tag.equals(receipt)) return false;
            forget();
            Editable content = getText();
            if (!live(content, end) || begin < 0 || begin >= end || end > content.length()
                    || !claimAt(op, content, end)) return false;
            int from = begin, to = end;
            long before = revision;
            content.delete(from, to);
            return completed(op, content, before, from, to, "");
        }
    }

    private final class ModernLink extends Link {
        ModernLink(InputConnection raw, String key) {
            super(raw, key);
        }

        @Override public boolean setComposingText(CharSequence value, int position,
                                                  android.view.inputmethod.TextAttribute attributes) {
            if (Build.VERSION.SDK_INT < 33) return false;
            if (active == this) forget();
            return super.setComposingText(value, position, attributes);
        }

        @Override public boolean setComposingRegion(int start, int end,
                                                    android.view.inputmethod.TextAttribute attributes) {
            if (Build.VERSION.SDK_INT < 33) return false;
            if (active == this) forget();
            return super.setComposingRegion(start, end, attributes);
        }
    }
}
