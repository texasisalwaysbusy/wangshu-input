#pragma once

#include "engine.h"
#include <cstddef>
#include <cstdint>
#include <mutex>

struct OrtApi;
struct OrtApiBase;
struct OrtRunOptions;

namespace wangshu {

// The host owns the verified runtime and model buffers. A model is used by one
// background worker, which must finish before the host releases the runtime.
class ChineseNextWord {
public:
    ChineseNextWord(const OrtApiBase* runtime, const void* graph, size_t graphSize,
                    std::string_view vocabulary);
    ~ChineseNextWord();
    ChineseNextWord(const ChineseNextWord&) = delete;
    ChineseNextWord& operator=(const ChineseNextWord&) = delete;

    struct Prediction {
        int id;
        float logit;
        std::string token;
    };

    class Cancellation {
    public:
        void cancel();
        bool cancelled() const;

    private:
        friend class ChineseNextWord;
        mutable std::mutex mutex_;
        bool cancelled_ = false;
        const OrtApi* api_ = nullptr;
        OrtRunOptions* options_ = nullptr;
    };

    std::vector<Prediction> rank(std::u16string_view context, Cancellation* cancellation = nullptr) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

std::vector<Candidate> addChineseNextWords(const std::vector<Candidate>& baseline,
    const std::string& before, const std::string& after, const ChineseNextWord& model,
    ChineseNextWord::Cancellation* cancellation = nullptr);

}  // namespace wangshu
