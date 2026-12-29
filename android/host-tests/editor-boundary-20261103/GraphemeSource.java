package org.wangshu.ime;

import java.util.Arrays;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** JVM-only approximation for tests without a JNI library. Never packaged. */
final class GraphemeSource {
    private static final Pattern CLUSTER = Pattern.compile("\\X");

    static int[] offsets(String text) {
        Matcher matcher = CLUSTER.matcher(text);
        int[] results = new int[text.length() + 1];
        int used = 1;
        while (matcher.find()) results[used++] = matcher.end();
        return Arrays.copyOf(results, used);
    }
}
