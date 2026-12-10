#include <jni.h>
#include <memory>
#include <mutex>
#include <new>
#include "engine.h"
#ifdef WANGSHU_NEXT_WORD_MODEL
#include "chinese_next_word.h"
#include <android/asset_manager_jni.h>
#include <dlfcn.h>
#include <onnxruntime_c_api.h>
#endif
static std::shared_ptr<const wangshu::Engine> activeEngine=std::make_shared<wangshu::Engine>();
static std::mutex loadMutex;

static std::shared_ptr<const wangshu::Engine> engineSnapshot(){
    return std::atomic_load(&activeEngine);
}

static std::string str(JNIEnv* e,jstring s){if(!s)return {};const jchar* data=e->GetStringChars(s,nullptr);std::u16string v(reinterpret_cast<const char16_t*>(data),e->GetStringLength(s));e->ReleaseStringChars(s,data);return wangshu::utf8(v);}
static jstring java(JNIEnv* e,const std::string& s){auto u=wangshu::utf16(s);return e->NewString(reinterpret_cast<const jchar*>(u.data()),static_cast<jsize>(u.size()));}
extern "C" JNIEXPORT jlong JNICALL Java_org_wangshu_ime_NativeBridge_load(JNIEnv* e,jclass,jstring path){
    std::lock_guard<std::mutex> lock(loadMutex);
    auto replacement=std::make_shared<wangshu::Engine>();
    if(!replacement->load(str(e,path)))return 0;
    auto entries=static_cast<jlong>(replacement->entries());
    // Readers keep their own immutable engine while a replacement is built.
    std::atomic_store(&activeEngine,std::shared_ptr<const wangshu::Engine>(std::move(replacement)));
    return entries;
}
static jobjectArray candidatePairs(JNIEnv* e, const std::vector<wangshu::Candidate>& list) {
    jobjectArray out=e->NewObjectArray(static_cast<jsize>(list.size()*2),e->FindClass("java/lang/String"),nullptr);
    for (size_t i=0; i<list.size(); ++i) {
        jstring a=java(e,list[i].text), b=java(e,list[i].annotation);
        e->SetObjectArrayElement(out,i*2,a);
        e->SetObjectArrayElement(out,i*2+1,b);
        e->DeleteLocalRef(a);
        e->DeleteLocalRef(b);
    }
    return out;
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_lookup(JNIEnv* e,jclass,jstring input,jint page) {
    return candidatePairs(e,engineSnapshot()->lookup(str(e,input),9,page<0?0:static_cast<size_t>(page)));
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_lookupFuzzyVariant(JNIEnv* e,jclass,jstring input) {
    return candidatePairs(e,engineSnapshot()->lookupFuzzyVariant(str(e,input)));
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_symbols(JNIEnv* e,jclass,jstring category){auto list=engineSnapshot()->symbols(str(e,category));jobjectArray out=e->NewObjectArray(static_cast<jsize>(list.size()*2),e->FindClass("java/lang/String"),nullptr);for(size_t i=0;i<list.size();i++){jstring a=java(e,list[i].text),b=java(e,list[i].alias);e->SetObjectArrayElement(out,i*2,a);e->SetObjectArrayElement(out,i*2+1,b);e->DeleteLocalRef(a);e->DeleteLocalRef(b);}return out;}
extern "C" JNIEXPORT jstring JNICALL Java_org_wangshu_ime_NativeBridge_voiceMath(JNIEnv* e,jclass,jstring text){return java(e,engineSnapshot()->voiceMath(str(e,text)));}
extern "C" JNIEXPORT jstring JNICALL Java_org_wangshu_ime_NativeBridge_punctuation(JNIEnv* e,jclass,jint c,jboolean chinese){return java(e,engineSnapshot()->punctuation(static_cast<char>(c),chinese));}

// Prediction contexts must be validated before UTF-16 is converted: utf8()
// deliberately repairs lone surrogates for existing APIs, which would otherwise
// hide malformed earlier lines from the prediction provider's whole-input guard.
static bool predictionText(JNIEnv* e,jstring source,std::string& output){
    if(!source){output.clear();return true;}
    jsize length=e->GetStringLength(source);if(length>32768)return false;
    const jchar* data=e->GetStringChars(source,nullptr);if(!data)return false;
    bool valid=true;
    for(jsize i=0;i<length;i++){
        jchar c=data[i];
        if(c>=0xd800&&c<=0xdbff){if(++i>=length||data[i]<0xdc00||data[i]>0xdfff){valid=false;break;}}
        else if(c>=0xdc00&&c<=0xdfff){valid=false;break;}
    }
    if(valid)output=wangshu::utf8(std::u16string(reinterpret_cast<const char16_t*>(data),static_cast<size_t>(length)));
    e->ReleaseStringChars(source,data);return valid;
}
static jobjectArray predictionRows(JNIEnv* env,const std::vector<wangshu::Candidate>& list){
    jobjectArray out=env->NewObjectArray(static_cast<jsize>(list.size()*2),env->FindClass("java/lang/String"),nullptr);
    if(!out)return nullptr;
    for(size_t i=0;i<list.size();i++){
        jstring value=java(env,list[i].text),label=java(env,list[i].annotation);
        env->SetObjectArrayElement(out,i*2,value);
        env->SetObjectArrayElement(out,i*2+1,label);
        env->DeleteLocalRef(value);
        env->DeleteLocalRef(label);
    }
    return out;
}
static jobjectArray prediction(JNIEnv* env,jstring before,jstring after,bool english,bool numericPanel){
    std::string left,right;
    if(!predictionText(env,before,left)||!predictionText(env,after,right)){
        if(env->ExceptionCheck())return nullptr;
        return predictionRows(env,{});
    }
    return predictionRows(env,engineSnapshot()->predictForDisplay(left,right,english,numericPanel));
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_predict(JNIEnv* env,jclass,jstring before,jstring after,jboolean english){
    return prediction(env,before,after,english,false);
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_predictInNumbers(JNIEnv* env,jclass,jstring before,jstring after,jboolean english){
    return prediction(env,before,after,english,true);
}

#ifdef WANGSHU_NEXT_WORD_MODEL
namespace {
struct ModelRuntime {
    using Library = std::unique_ptr<void,int(*)(void*)>;
    Library library{dlopen("libonnxruntime.so",RTLD_NOW|RTLD_LOCAL),dlclose};
    std::unique_ptr<wangshu::ChineseNextWord> model;

    explicit ModelRuntime(AAssetManager* assets) {
        if(!library||!assets)return;
        const auto getApi=reinterpret_cast<const OrtApiBase*(ORT_API_CALL*)()>(
            dlsym(library.get(),"OrtGetApiBase"));
        if(!getApi)return;
        using Asset=std::unique_ptr<AAsset,void(*)(AAsset*)>;
        Asset graph(AAssetManager_open(assets,"prediction/model_int8_dynamic.onnx",AASSET_MODE_BUFFER),AAsset_close);
        Asset vocab(AAssetManager_open(assets,"prediction/vocab.json",AASSET_MODE_BUFFER),AAsset_close);
        if(!graph||!vocab)return;
        const auto* graphData=AAsset_getBuffer(graph.get());
        const auto* words=static_cast<const char*>(AAsset_getBuffer(vocab.get()));
        if(!graphData||!words)return;
        model=std::make_unique<wangshu::ChineseNextWord>(getApi(),graphData,
            static_cast<size_t>(AAsset_getLength64(graph.get())),
            std::string_view(words,static_cast<size_t>(AAsset_getLength64(vocab.get()))));
    }
};
std::mutex modelWorker;

wangshu::ChineseNextWord::Cancellation* predictionCancellation(jlong handle) {
    return reinterpret_cast<wangshu::ChineseNextWord::Cancellation*>(static_cast<intptr_t>(handle));
}
}
#endif

extern "C" JNIEXPORT jlong JNICALL Java_org_wangshu_ime_NativeBridge_createPredictionCancellation(
    JNIEnv*,jclass){
#ifdef WANGSHU_NEXT_WORD_MODEL
    return reinterpret_cast<intptr_t>(new(std::nothrow) wangshu::ChineseNextWord::Cancellation);
#else
    return 0;
#endif
}

extern "C" JNIEXPORT void JNICALL Java_org_wangshu_ime_NativeBridge_cancelPrediction(
    JNIEnv*,jclass,jlong handle){
#ifdef WANGSHU_NEXT_WORD_MODEL
    if(auto* cancellation=predictionCancellation(handle))cancellation->cancel();
#else
    (void)handle;
#endif
}

extern "C" JNIEXPORT void JNICALL Java_org_wangshu_ime_NativeBridge_destroyPredictionCancellation(
    JNIEnv*,jclass,jlong handle){
#ifdef WANGSHU_NEXT_WORD_MODEL
    delete predictionCancellation(handle);
#else
    (void)handle;
#endif
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_org_wangshu_ime_NativeBridge_enhanceChineseNextWords(
    JNIEnv* env,jclass,jobject assets,jstring before,jstring after,jobjectArray base,jlong handle){
#ifdef WANGSHU_NEXT_WORD_MODEL
    auto* cancellation=predictionCancellation(handle);
    if(!cancellation||cancellation->cancelled())return predictionRows(env,{});
    std::unique_lock<std::mutex> lock(modelWorker,std::try_to_lock);
    if(!lock.owns_lock()||!base)return predictionRows(env,{});
    try{
        const jsize count=env->GetArrayLength(base);
        if(count<=0||count>16||count%2)return predictionRows(env,{});
        std::string left,right;
        if(!predictionText(env,before,left)||!predictionText(env,after,right))
            return env->ExceptionCheck()?nullptr:predictionRows(env,{});
        std::vector<wangshu::Candidate> prior;
        for(jsize i=0;i<count;i+=2){
            auto value=static_cast<jstring>(env->GetObjectArrayElement(base,i));
            auto label=static_cast<jstring>(env->GetObjectArrayElement(base,i+1));
            wangshu::Candidate item;
            const bool ok=predictionText(env,value,item.text)&&predictionText(env,label,item.annotation);
            env->DeleteLocalRef(value);
            env->DeleteLocalRef(label);
            if(!ok)return env->ExceptionCheck()?nullptr:predictionRows(env,{});
            prior.push_back(std::move(item));
        }
        // The optional worker initializes the immutable package assets once.
        // A permanently unavailable package falls back for this process.
        if(cancellation->cancelled())return predictionRows(env,{});
        static const auto runtime=[&]()->std::unique_ptr<ModelRuntime>{
            try{return std::make_unique<ModelRuntime>(AAssetManager_fromJava(env,assets));}
            catch(const std::exception&){return {};}
        }();
        if(runtime&&runtime->model&&!cancellation->cancelled())return predictionRows(env,
            wangshu::addChineseNextWords(prior,left,right,*runtime->model,cancellation));
    }catch(const std::exception&){
        if(env->ExceptionCheck())return nullptr;
    }
#else
    (void)assets;
    (void)before;
    (void)after;
    (void)base;
    (void)handle;
#endif
    return predictionRows(env,{});
}
