package org.wangshu.ime;

/** Plain JVM policy checks. Compile against the same Android API as the app. */
public final class CandidateScrollChecks {
    private static int checks;

    private static void expect(boolean condition, String label) {
        if (!condition) throw new AssertionError(label);
        checks++;
    }

    public static void main(String[] args) {
        expect(args.length == 0, "no external data");
        for (int flags = 0; flags < 16; ++flags) {
            boolean used = (flags & 1) != 0;
            boolean newGroup = (flags & 2) != 0;
            boolean previousEmpty = (flags & 4) != 0;
            boolean nowEmpty = (flags & 8) != 0;
            boolean replace = CandidateScrollPosition.renew(used, newGroup, previousEmpty, nowEmpty);
            if (!used) expect(!replace, "typing without a gesture must reuse the strip");
            else if (newGroup) expect(replace, "retire a gesture from another page");
            else if (previousEmpty) expect(replace == !nowEmpty, "return from no matches");
            else expect(replace == nowEmpty, "same query retains the user's position");
        }

        for (int width : new int[]{0, 144, 264, 360, 604}) {
            for (int padding : new int[]{0, 16, 48}) {
                for (int row : new int[]{0, 48, 140, 252, 316, 480, 8192}) {
                    int left = CandidateScrollPosition.start(false, width, padding, row);
                    int right = CandidateScrollPosition.start(true, width, padding, row);
                    expect(left == 0, "LTR stays at item one");
                    expect(right >= 0 && right <= row, "RTL offset inside row");
                    int visible = Math.max(0, width - padding);
                    if (visible >= row) expect(right == 0, "no scrolling for short content");
                    else expect(right + visible == row, "RTL exposes the leading edge");
                }
            }
        }
        System.out.println("PASS " + checks + " pinyin viewport policy checks");
    }
}
