package org.wangshu.ime;

/** Transport checks, including a fresh VM with no JNI library on its search path. */
public final class UnicodeBridgeChecks {
    private static int checks;

    private static void require(boolean condition) {
        if (!condition) throw new AssertionError("bridge check " + (checks + 1));
        checks++;
    }

    private static boolean closed(String text) {
        GraphemeMap map = new GraphemeMap(text);
        return !map.available() && !map.isBoundary(0)
                && map.preceding(text.length()) == GraphemeMap.DONE
                && map.following(0) == GraphemeMap.DONE;
    }

    private static void checkMissing() {
        require(closed("hello"));
        require(closed("a\u0301")); // failed class initialization must also stay safe
        for (boolean forward : new boolean[]{false, true}) {
            var f = new EditorBoundaryChecks.Fixture();
            require(!f.actions.delete(forward));
            require(!f.actions.move(forward ? 1 : -1, false));
            require(f.first.text.equals("abcXYZ") && f.first.start == 3 && f.first.end == 3);
            require(f.first.commits + f.first.downs + f.first.deletes
                    + f.first.selections + f.first.finishes == 0);
        }
    }

    private static void checkLoaded() {
        require(GraphemeSource.offsets(null) == null);
        for (String invalid : new String[]{"\ud800", "\udc00", "x\ud800z", "a".repeat(131073)}) {
            require(closed(invalid));
        }
        GraphemeMap empty = new GraphemeMap("");
        require(empty.isBoundary(0) && empty.following(0) == -1 && empty.preceding(0) == -1);
        String joined = "\u0915\u094d\u0937";
        for (int count : new int[]{0, 254, 255, 256, 257, 1023, 32768, 100000, 131068}) {
            String text = "a".repeat(count) + joined + "\0";
            GraphemeMap map = new GraphemeMap(text);
            require(map.available() && map.isBoundary(count));
            require(!map.isBoundary(count + 1) && !map.isBoundary(count + 2));
            require(map.preceding(count + 2) == count && map.following(count + 1) == count + 3);
            require(map.preceding(count + 3) == count && map.following(count) == count + 3);
            require(map.following(count + 3) == text.length() && map.isBoundary(text.length()));
            require(map.preceding(0) == -1 && map.following(text.length()) == -1);
        }
    }

    public static void main(String[] args) {
        if (args.length == 0) checkLoaded();
        else if (args.length == 1 && args[0].equals("missing")) checkMissing();
        else throw new IllegalArgumentException();
        System.out.println("PASS bridge checks=" + checks + " missing=" + (args.length != 0));
    }
}
