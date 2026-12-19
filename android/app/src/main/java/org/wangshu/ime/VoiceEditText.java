package org.wangshu.ime;

import android.content.Context;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.Editable;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;
import android.widget.EditText;

/** Checks one voice action inside the focused editor, on the view thread. */
final class VoiceEditText extends EditText {
    private Link active;
    private long revision;
    private long lastChange;
    private int changedStart, removed, inserted;
    private String receipt;
    private int begin;
    private int end;

    VoiceEditText(Context context) {
        super(context);
    }

    private void forget() {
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
        if (receipt != null && (start != end || finish != end)) forget();
        if (receipt == null) lastChange = SystemClock.elapsedRealtimeNanos();
        super.onSelectionChanged(start, finish);
    }

    @Override protected void onFocusChanged(boolean focused, int direction, Rect previous) {
        if (!focused) forget();
        super.onFocusChanged(focused, direction, previous);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        if (!focused) forget();
        super.onWindowFocusChanged(focused);
    }

    @Override protected void onDetachedFromWindow() {
        active = null;
        forget();
        super.onDetachedFromWindow();
    }

    @Override public InputConnection onCreateInputConnection(EditorInfo info) {
        forget();
        active = null;
        InputConnection raw = super.onCreateInputConnection(info);
        if (raw == null) return null;
        String key = VoiceEditChannel.open(info);
        active = Build.VERSION.SDK_INT >= 33 ? new ModernLink(raw, key) : new Link(raw, key);
        return active;
    }

    private class Link extends InputConnectionWrapper {
        final String key;

        Link(InputConnection target, String key) {
            super(target, false);
            this.key = key;
        }

        private boolean live(Editable value, int caret) {
            return active == this && hasFocus() && hasWindowFocus() && isAttachedToWindow()
                    && isEnabled() && value != null && value == getText()
                    && getSelectionStart() == caret && getSelectionEnd() == caret
                    && BaseInputConnection.getComposingSpanStart(value) < 0
                    && BaseInputConnection.getComposingSpanEnd(value) < 0;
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
            if (active == this) {
                active = null;
                forget();
            }
            super.closeConnection();
        }

        private boolean insert(VoiceEditChannel.Operation op) {
            Editable content = getText();
            int start = getSelectionStart();
            String plain = op.text;
            if (!VoiceEditChannel.matches(op.tag, key, start, lastChange) || !live(content, start)
                    || plain.isEmpty() || plain.length() > 32768 - content.length()
                    || !op.claim(content, start)) return false;
            int size = content.length();
            int destination = start + plain.length();
            forget();
            long before = revision;
            boolean accepted = super.commitText(plain, 1);
            if (accepted && revision == before + 1 && live(content, destination)
                    && changedStart == start && removed == 0 && inserted == plain.length()
                    && content.length() == size + plain.length()
                    && plain.contentEquals(content.subSequence(start, destination))) {
                begin = start;
                end = destination;
                receipt = op.tag;
            }
            return accepted;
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
                    || !op.claim(content, end)) return false;
            content.delete(begin, end);
            return true;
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
