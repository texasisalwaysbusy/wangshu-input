package org.wangshu.ime;

/** Shared with the Windows editor. This entry point never loads a model or dictionary. */
final class GraphemeSource {
    static {
        System.loadLibrary("wangshuime");
    }

    private GraphemeSource() {}

    static native int[] offsets(String text);
}
