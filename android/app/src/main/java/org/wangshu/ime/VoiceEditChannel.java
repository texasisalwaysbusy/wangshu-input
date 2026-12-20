package org.wangshu.ime;

import android.os.Bundle;
import android.os.SystemClock;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import java.util.UUID;
import java.util.function.BooleanSupplier;

/** Optional, same-UI-thread voice edits for Wangshu's own fields. */
final class VoiceEditChannel {
    private static final String PREFIX = "org.wangshu.ime.voice.v2.";
    private static final String CONNECTION = PREFIX + "connection";
    private static final String TAG = PREFIX + "edit";
    private static final String TIME = PREFIX + "sent";
    static final String INSERT = PREFIX + "insert";
    static final String UNDO = PREFIX + "undo";
    static final long MAX_DELAY_MS = 1000;
    private static final int UUID_LENGTH = 36;

    private VoiceEditChannel() {}

    static String open(EditorInfo info) {
        String connection = UUID.randomUUID().toString();
        info.extras = info.extras == null ? new Bundle() : new Bundle(info.extras);
        info.extras.putString(CONNECTION, connection);
        return connection;
    }

    static String connection(EditorInfo info) {
        if (info == null || !"org.wangshu.ime".equals(info.packageName) || info.extras == null) return null;
        try {
            String token = info.extras.getString(CONNECTION);
            return token != null && token.length() == UUID_LENGTH ? token : null;
        } catch (RuntimeException badExtras) {
            return null;
        }
    }

    static String issue(String connection, int caret) {
        return connection + "/" + UUID.randomUUID() + "/" + caret + "/" + SystemClock.elapsedRealtimeNanos();
    }

    static boolean matches(String tag, String connection, int caret, long since) {
        int delimiter = 2 * UUID_LENGTH + 1;
        if (connection == null || caret < 0 || tag == null || tag.length() > delimiter + 31
                || !tag.startsWith(connection + "/")) return false;
        String position = "/" + caret + "/";
        if (!tag.startsWith(position, delimiter)) return false;
        try {
            long sent = Long.parseLong(tag.substring(delimiter + position.length()));
            long now = SystemClock.elapsedRealtimeNanos();
            return sent > since && sent <= now && now - sent <= MAX_DELAY_MS * 1_000_000L;
        } catch (NumberFormatException malformed) {
            return false;
        }
    }

    // Only random identifiers and timing cross the input connection. A later
    // dispatch or a different Looper cannot retrieve text or perform an edit.
    private static final ThreadLocal<Operation> pending = new ThreadLocal<>();

    static final class Operation {
        final String tag;
        final String text;
        final SplitSelection.Snapshot expected;
        private final BooleanSupplier current;
        private final long sent;
        private boolean used;
        private BooleanSupplier result;

        // Only the receiving view may supply a result, after performing the edit.
        // The check lives no longer than the synchronous command.
        boolean completed(BooleanSupplier check) {
            if (!used || pending.get() != this || result != null || !check.getAsBoolean()) return false;
            result = check;
            return true;
        }

        private boolean confirmed() {
            // The deadline applies before execution. A slow return after a
            // completed edit must not convert a verified write into a retry.
            return pending.get() == this && result != null && result.getAsBoolean();
        }

        Operation(String tag, String text, SplitSelection.Snapshot expected, BooleanSupplier current) {
            this.tag = tag;
            this.text = text;
            this.expected = expected;
            this.current = current;
            sent = SystemClock.elapsedRealtime();
        }

        boolean claim(CharSequence document, int caret) {
            if (used || pending.get() != this || expected.start != caret || expected.end != caret
                    || !expected.text.contentEquals(document)) return false;
            long now = SystemClock.elapsedRealtime();
            if (now < sent || now - sent > MAX_DELAY_MS || !current.getAsBoolean()) return false;
            used = true;
            return true;
        }
    }

    static boolean send(InputConnection editor, String tag, String text,
                        SplitSelection.Snapshot expected, BooleanSupplier current) {
        if (pending.get() != null || tag == null || expected == null) return false;
        Operation op = new Operation(tag, text, expected, current);
        Bundle args = new Bundle();
        args.putString(TAG, tag);
        args.putLong(TIME, op.sent);
        pending.set(op);
        try {
            boolean sent = editor.performPrivateCommand(text == null ? UNDO : INSERT, args);
            // A transport acknowledgement alone does not certify an edit. A
            // forwarding connection may also have changed the field on return.
            return sent && op.confirmed();
        } finally {
            op.result = null;
            pending.remove();
        }
    }

    static Operation receive(String action, Bundle args) {
        Operation op = pending.get();
        if (op == null || op.used || args == null || !(op.text == null ? UNDO : INSERT).equals(action))
            return null;
        try {
            return op.tag.equals(args.getString(TAG)) && op.sent == args.getLong(TIME, -1L) ? op : null;
        } catch (RuntimeException invalid) {
            return null;
        }
    }
}
