#pragma once

#include "engine.h"
#include <cstddef>
#include <cstdint>

struct OrtApiBase;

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

    std::vector<Prediction> rank(std::u16string_view context) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

std::vector<Candidate> addChineseNextWords(const std::vector<Candidate>& baseline,
    const std::string& before, const std::string& after, const ChineseNextWord& model);

}  // namespace wangshu
