package org.wangshu.ime;

import java.util.Arrays;

/** One bounded, immutable snapshot of extended grapheme boundaries in UTF-16 units. */
final class GraphemeMap {
    static final int DONE = -1;
    private final int[] offsets;

    GraphemeMap(String text) {
        int[] result;
        try {
            result = GraphemeSource.offsets(text);
        } catch (LinkageError | RuntimeException unavailable) {
            result = null;
        }
        offsets = result != null && result.length > 0 && result[0] == 0
                && result[result.length - 1] == text.length() ? result : null;
    }

    boolean available() {
        return offsets != null;
    }

    boolean isBoundary(int position) {
        return available() && Arrays.binarySearch(offsets, position) >= 0;
    }

    int preceding(int position) {
        if (!available()) return DONE;
        int index = Arrays.binarySearch(offsets, position);
        int previous = (index < 0 ? ~index : index) - 1;
        return previous < 0 ? DONE : offsets[previous];
    }

    int following(int position) {
        if (!available()) return DONE;
        int index = Arrays.binarySearch(offsets, position);
        int next = index < 0 ? ~index : index + 1;
        return next >= offsets.length ? DONE : offsets[next];
    }
}
