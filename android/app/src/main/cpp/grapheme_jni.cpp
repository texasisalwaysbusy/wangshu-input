#include "grapheme.h"
#include <jni.h>

#include <algorithm>
#include <string>

// Return UTF-16 offsets, including both ends. Never transport editor text as
// modified UTF-8: a lone surrogate must still be detectable by the shared core.
extern "C" JNIEXPORT jintArray JNICALL
Java_org_wangshu_ime_GraphemeSource_offsets(JNIEnv* env, jclass, jstring value) {
    if (!value) return nullptr;
    const jsize length = env->GetStringLength(value);
    if (length < 0 || length > 131072) return nullptr;
    try {
        std::u16string text(static_cast<size_t>(length), u'\0');
        const jchar* raw = env->GetStringChars(value, nullptr);
        if (!raw) return nullptr;
        std::copy_n(raw, length, text.begin());
        env->ReleaseStringChars(value, raw);

        auto positions = wangshu::grapheme::boundaries(text);
        if (!positions) return nullptr;
        const jsize count = static_cast<jsize>(positions->size());
        jintArray result = env->NewIntArray(count);
        if (!result) return nullptr;
        constexpr jsize block = 256;
        jint offsets[block];
        for (jsize i = 0; i < count; i += block) {
            const jsize n = std::min(block, count - i);
            std::copy_n(positions->begin() + i, n, offsets);
            env->SetIntArrayRegion(result, i, n, offsets);
            if (env->ExceptionCheck()) return nullptr;
        }
        return result;
    } catch (...) {
        return nullptr;
    }
}
