#include <jni.h>
#include <new>
#include "voice_tone.h"

namespace {
using wangshu::voice::ToneGuard;
constexpr int MaxReadSamples = 1600;

ToneGuard& guardFrom(jlong handle) {
    return *reinterpret_cast<ToneGuard*>(handle);
}
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_wangshu_ime_NativeBridge_createToneGuard(JNIEnv*,jclass) {
    return reinterpret_cast<jlong>(new (std::nothrow) ToneGuard());
}

extern "C" JNIEXPORT jint JNICALL
Java_org_wangshu_ime_NativeBridge_observeTone(JNIEnv* env,jclass,jlong handle,jshortArray pcm,jint count) {
    if (count < 0 || count > MaxReadSamples) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "voice input block size");
        return 0;
    }
    jshort samples[MaxReadSamples];
    env->GetShortArrayRegion(pcm,0,count,samples);
    if (env->ExceptionCheck()) return 0;
    auto& guard = guardFrom(handle);
    const int priorStart = guard.speechStart();
    guard.accept(samples,count);
    if (guard.blocked()) return -1;
    if (guard.previewBlocked()) return -2;
    return priorStart == guard.speechStart() ? 0 : guard.speechStart();
}

extern "C" JNIEXPORT jint JNICALL
Java_org_wangshu_ime_NativeBridge_decodableToneEnd(JNIEnv*,jclass,jlong handle) {
    return guardFrom(handle).decodableEnd();
}

extern "C" JNIEXPORT jint JNICALL
Java_org_wangshu_ime_NativeBridge_endTone(JNIEnv*,jclass,jlong handle) {
    return guardFrom(handle).speechEnd();
}

extern "C" JNIEXPORT void JNICALL
Java_org_wangshu_ime_NativeBridge_destroyToneGuard(JNIEnv*,jclass,jlong handle) {
    delete reinterpret_cast<ToneGuard*>(handle);
}
