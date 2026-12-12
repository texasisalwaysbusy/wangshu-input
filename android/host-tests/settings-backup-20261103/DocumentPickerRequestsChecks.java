package org.wangshu.ime;

/** No Android framework or document provider is needed to check request code allocation. */
public final class DocumentPickerRequestsChecks {
    private static void check(boolean condition, String description) {
        if (!condition) throw new AssertionError(description);
        System.out.println("PASS " + description);
    }

    public static void main(String[] args) {
        int first = DocumentPickerRequests.claim();
        check(first >= 0x100, "old fixed import and export codes remain reserved");
        int saved = DocumentPickerRequests.nextCode();
        int second = DocumentPickerRequests.claim();
        check(second == saved && second != first, "a retry cannot consume a cancelled result");
        DocumentPickerRequests.restore(saved);
        check(DocumentPickerRequests.claim() > second, "old state cannot rewind a live allocator");
        DocumentPickerRequests.restore(0xffff);
        check(DocumentPickerRequests.claim() == 0xffff, "last valid picker code is usable");
        check(DocumentPickerRequests.claim() == -1, "allocation stops without wrapping");
        DocumentPickerRequests.restore(first);
        check(DocumentPickerRequests.claim() == -1, "restoring old state cannot recycle an exhausted code");
    }
}
