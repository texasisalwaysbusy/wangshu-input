package org.wangshu.ime;
import android.content.res.AssetManager;

final class NativeBridge {
    static {System.loadLibrary("wangshuime");}
    static native long load(String directory);
    static native String[] lookup(String input,int page);
    static native String[] lookupFuzzyVariant(String spelling);
    static native String[] predict(String before,String after,boolean english);
    static native String[] predictInNumbers(String before,String after,boolean english);
    static native long createPredictionCancellation();
    static native void cancelPrediction(long cancellation);
    static native void destroyPredictionCancellation(long cancellation);
    static native String[] enhanceChineseNextWords(AssetManager assets,String before,String after,String[] base,long cancellation);
    static native String[] symbols(String category);
    static native long createToneGuard();
    // -1 blocks preview and final text, -2 only preview. Positive values restart at that frame.
    static native int observeTone(long guard,short[] samples,int count);
    static native int decodableToneEnd(long guard);
    static native int endTone(long guard);
    static native void destroyToneGuard(long guard);
    static native String voiceMath(String text);
    static native String punctuation(int ascii,boolean chinese);
}
