package org.wangshu.ime;

import android.os.Bundle;
import android.os.SystemClock;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import java.util.UUID;
import java.util.WeakHashMap;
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

    // Only the opt-in view and IME on the same UI thread can share a revision.
    // A weak key is the random connection id held by Link. No view or editor
    // contents are retained here, even if a link never receives closeConnection.
    private static final ThreadLocal<WeakHashMap<String, Revision>> fields =
            ThreadLocal.withInitial(WeakHashMap::new);

    // A synchronous receipt for a single pending key. No second edit is
    // allowed on the basis of an acknowledgement of transport alone.
    static BooleanSupplier observePrefix(String key, String prefix) {
        if (key == null) return () -> true;
        if (prefix.isEmpty()) return unchangedField(key);
        Revision field = fields.get().get(key);
        if (field == null || field.writing || field.writer == null) return () -> false;
        Writer writer = field.writer.get();
        if (writer == null) return () -> false;
        Thread owner = Thread.currentThread();
        BooleanSupplier accepted = writer.observePrefix(prefix);
        return () -> owner == Thread.currentThread() && !field.writing
                && fields.get().get(key) == field && field.writer.get() == writer
                && accepted.getAsBoolean();
    }

    // The process-local view can apply the key now, without queuing an
    // ordinary transport message that could outlive the active selection.
    // Never replay an attempted local write, including a rejected write.
    static boolean type(String key, String value, BooleanSupplier ordinary) {
        if (key == null) return ordinary.getAsBoolean();
        Revision field = fields.get().get(key);
        if (field == null || field.writing) return false;
        if (field.writer == null) return ordinary.getAsBoolean();
        Writer writer = field.writer.get();
        if (writer == null) return false;
        if (!writer.acceptsTyping()) return ordinary.getAsBoolean();
        field.writing = true;
        try {
            return writer.typeHere(value);
        } finally {
            field.writing = false;
        }
    }

    interface Writer {
        default boolean acceptsTyping() { return false; }
        default boolean typeHere(String value) { return false; }
        default BooleanSupplier observePrefix(String prefix) { return () -> false; }
        boolean replace(String expected, int anchor, int caret, int from, int to,
                        String value, int after, BooleanSupplier current);
    }

    private static final class Revision {
        long count;
        java.lang.ref.WeakReference<Writer> writer;
        boolean writing;
    }

    static void attach(String key, Writer link) {
        Revision field = fields.get().get(key);
        if (field == null || field.writer != null) throw new IllegalStateException("Inactive editor");
        field.writer = new java.lang.ref.WeakReference<>(link);
    }

    // No text or edit permission crosses a process boundary. Only the live
    // connection registered by our own EditText on this UI thread can answer.
    static Writer capture(String key) {
        Revision field = fields.get().get(key);
        BooleanSupplier stable = unchangedField(key);
        return new Writer() {
            private boolean consumed;
            @Override public boolean replace(String expected, int anchor, int caret, int from, int to,
                                             String value, int after, BooleanSupplier current) {
                if (consumed || field == null || field.writing || field.writer == null
                        || !stable.getAsBoolean()) return false;
                consumed = true;
                Writer receiver = field.writer.get();
                if (receiver == null) return false;
                field.writing = true;
                try {
                    return receiver.replace(expected, anchor, caret, from, to, value, after,
                            () -> stable.getAsBoolean() && current.getAsBoolean() && stable.getAsBoolean());
                } finally {
                    field.writing = false;
                }
            }
        };
    }

    static boolean fieldAvailable(String key) {
        return key == null || fields.get().containsKey(key);
    }

    static BooleanSupplier unchangedField(String key) {
        if (key == null) return () -> true;
        Revision field = fields.get().get(key);
        if (field == null) return () -> false;
        long before = field.count;
        Thread owner = Thread.currentThread();
        return () -> owner == Thread.currentThread() && field.count == before
                && fields.get().get(key) == field;
    }

    static void fieldChanged(String key) {
        Revision field = fields.get().get(key);
        if (field != null) field.count++;
    }

    static void retireField(String key) {
        fields.get().remove(key);
    }

    static String open(EditorInfo info) {
        String connection = UUID.randomUUID().toString();
        info.extras = info.extras == null ? new Bundle() : new Bundle(info.extras);
        info.extras.putString(CONNECTION, connection);
        fields.get().put(connection, new Revision());
        return connection;
    }

    static String connection(EditorInfo info) {
        if (info == null || !"org.wangshu.ime".equals(info.packageName)) return null;
        return editConnection(info);
    }

    static String editConnection(EditorInfo info) {
        if (info == null || info.extras == null || (!"org.wangshu.ime".equals(info.packageName)
                && !"org.wangshu.ime.typingpreview".equals(info.packageName))) return null;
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
            // Reserve before calling the owner. Reentrant forwarding must
            // never execute the same operation twice, even on rejection.
            used = true;
            if (!inTime() || !current.getAsBoolean()) return false;
            return pending.get() == this && inTime();
        }

        private boolean inTime() {
            long now = SystemClock.elapsedRealtime();
            return now >= sent && now - sent <= MAX_DELAY_MS;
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
