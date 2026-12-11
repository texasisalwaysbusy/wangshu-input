#define WIN32_LEAN_AND_MEAN
#include "next_word_provider.h"
#include "../core/chinese_next_word.h"

#include <wincrypt.h>
#include <array>
#include <mutex>

namespace wangshu {
namespace {
class ReadFileHandle {
public:
    explicit ReadFileHandle(const std::filesystem::path& path)
        : value_(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)) {}
    ~ReadFileHandle(){if(value_!=INVALID_HANDLE_VALUE)CloseHandle(value_);}
    ReadFileHandle(const ReadFileHandle&)=delete;
    ReadFileHandle& operator=(const ReadFileHandle&)=delete;

    std::string verified(DWORD expectedSize,std::string_view sha) const {
        LARGE_INTEGER size{};
        if(value_==INVALID_HANDLE_VALUE||!GetFileSizeEx(value_,&size)||size.QuadPart!=expectedSize)return {};
        std::string bytes(expectedSize,'\0');
        DWORD got=0;
        if(!ReadFile(value_,bytes.data(),expectedSize,&got,nullptr)||got!=expectedSize)return {};
        std::array<BYTE,32> digest{};
        DWORD count=static_cast<DWORD>(digest.size());
        if(!CryptHashCertificate2(L"SHA256",0,nullptr,reinterpret_cast<const BYTE*>(bytes.data()),
                got,digest.data(),&count)||count!=digest.size()) return {};
        std::array<char,64> hex{};
        constexpr char digits[]="0123456789abcdef";
        for(size_t i=0;i<digest.size();i++){
            hex[2*i]=digits[digest[i]>>4];
            hex[2*i+1]=digits[digest[i]&15];
        }
        return std::string_view(hex.data(),hex.size())==sha?std::move(bytes):std::string{};
    }
private:
    HANDLE value_;
};

struct RuntimeDeleter {
    void operator()(std::remove_pointer_t<HMODULE>* module) const {if(module)FreeLibrary(module);}
};

class BundledNextWord {
public:
    explicit BundledNextWord(std::filesystem::path folder):folder_(std::move(folder)){}

    void prepare() {
        std::lock_guard<std::mutex> lock(mutex_);
        ensureModel();
    }

    std::vector<Candidate> predict(const std::vector<Candidate>& base,
            const std::string& before,const std::string& after,PredictionTask::Cancellation& cancellation) {
        if(cancellation.cancelled())return {};
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock())return {};
        ensureModel();
        if(!model_)return {};
        ChineseNextWord::Cancellation run;
        if(!cancellation.attach(&run,[](void* active){
            static_cast<ChineseNextWord::Cancellation*>(active)->cancel();
        }))return {};
        const auto detach=[](PredictionTask::Cancellation* bound){bound->detach();};
        std::unique_ptr<PredictionTask::Cancellation,decltype(detach)> binding(&cancellation,detach);
        return addChineseNextWords(base,before,after,*model_,&run);
    }
private:
    void ensureModel() {
        if(attempted_)return;
        attempted_=true;
        const auto dll=folder_/L"onnxruntime.dll";
        ReadFileHandle runtimeFile(dll);
        if(runtimeFile.verified(18093408,"590ef4358a8fb8e4fcea23113838eed4384f12f358eab4412d6c3e22e3048a0e").empty())return;
        auto graph=ReadFileHandle(folder_/L"model_int8_dynamic.onnx").verified(
            19720256,"85b9e8915bd22a5ac1312146df37d77ee3453b9c836c89e666977e7c118a4225");
        auto words=ReadFileHandle(folder_/L"vocab.json").verified(
            141139,"3f7a6aa773afe6dacf75701f7861257d36a46a26ac70c0f8ee6dd4032cc3b9c2");
        if(graph.empty()||words.empty())return;
        runtime_.reset(LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32));
        if(!runtime_)return;
        using GetApiBase=const OrtApiBase*(WINAPI*)();
        const auto getApi=reinterpret_cast<GetApiBase>(GetProcAddress(runtime_.get(),"OrtGetApiBase"));
        if(getApi)model_=std::make_unique<ChineseNextWord>(getApi(),graph.data(),graph.size(),words);
    }
    std::filesystem::path folder_;
    std::mutex mutex_;
    bool attempted_=false;
    std::unique_ptr<std::remove_pointer_t<HMODULE>,RuntimeDeleter> runtime_;
    std::unique_ptr<ChineseNextWord> model_;
};
}

PredictionTask::Provider makeBundledNextWord(const std::filesystem::path& location) {
    if(!location.is_absolute()||sizeof(void*)!=8)return {};
    auto bundle=std::make_shared<BundledNextWord>(location);
    return {
        [bundle](const std::vector<Candidate>& base,const std::string& before,
                 const std::string& after,PredictionTask::Cancellation& cancellation) {
            return bundle->predict(base,before,after,cancellation);
        },
        [bundle]{bundle->prepare();}
    };
}
}
