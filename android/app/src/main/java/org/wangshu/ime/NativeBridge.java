package org.wangshu.ime;
import android.content.res.AssetManager;

final class NativeBridge {
    static {System.loadLibrary("wangshuime");}
    static native long load(String directory);
    static native String[] lookup(String input,int page);
    static native String[] predict(String before,String after,boolean english);
    static native String[] predictInNumbers(String before,String after,boolean english);
    static native String[] enhanceChineseNextWords(AssetManager assets,String before,String after,String[] base);
    static native String[] symbols(String category);
    static native String voiceMath(String text);
    static native String punctuation(int ascii,boolean chinese);
}
