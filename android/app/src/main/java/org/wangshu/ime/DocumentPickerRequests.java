package org.wangshu.ime;

/** Codes shared by document pickers. Saved state never contains a URI or a pending payload. */
final class DocumentPickerRequests {
    static final String STATE_KEY = "nextExportRequest";
    private static int next = 0x100;

    private DocumentPickerRequests() {}

    static synchronized int claim() {
        return next <= 0xffff ? next++ : -1;
    }

    static synchronized void restore(int savedNext) {
        next = Math.max(next, savedNext);
    }

    static synchronized int nextCode() {
        return next;
    }
}