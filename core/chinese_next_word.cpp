#include "chinese_next_word.h"
#include "local_predictions.h"
#include "nlohmann/json.hpp"

#include <onnxruntime_c_api.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <stdexcept>

namespace wangshu {
namespace {
constexpr size_t VocabularySize = 8000;
constexpr size_t MaximumPositions = 64;
constexpr size_t RankLimit = 64;
constexpr size_t NextWordLimit = 4;
constexpr size_t ModelBytes = 19720256;
constexpr size_t VocabularyBytes = 141139;

template<class T>
using OrtObject = std::unique_ptr<T, void (ORT_API_CALL *)(T*)>;

void check(const OrtApi& api, OrtStatus* status) {
    if (!status) return;
    OrtObject<OrtStatus> owned(status, api.ReleaseStatus);
    // Runtime diagnostics can contain local paths. Keep the exposed failure
    // generic so its caller can fall back without recording context.
    throw std::runtime_error("Chinese next-word runtime call failed");
}

const OrtApi& apiFor(const OrtApiBase* runtime) {
    const auto* api = runtime ? runtime->GetApi(ORT_API_VERSION) : nullptr;
    if (!api) throw std::runtime_error("Chinese next-word runtime API unavailable");
    return *api;
}

bool completion(const Candidate& candidate) {
    return candidate.annotation == "语料补全" || candidate.annotation == "词典补全";
}

bool hanWord(std::u16string_view word) {
    return !word.empty() && word.size() <= 8 &&
        std::all_of(word.begin(), word.end(), local_prediction::han);
}

void requireTensor(const OrtApi& api, const OrtTypeInfo* type,
                   ONNXTensorElementDataType expected, size_t rank, bool vocabularyAxis) {
    const OrtTensorTypeAndShapeInfo* tensor = nullptr;
    check(api, api.CastTypeInfoToTensorInfo(type, &tensor));
    if (!tensor) throw std::runtime_error("Chinese next-word graph tensor type is missing");
    ONNXTensorElementDataType element;
    size_t dims = 0;
    check(api, api.GetTensorElementType(tensor, &element));
    check(api, api.GetDimensionsCount(tensor, &dims));
    if (element != expected || dims != rank)
        throw std::runtime_error("Chinese next-word graph type mismatch");
    std::array<int64_t, 3> axes{};
    check(api, api.GetDimensions(tensor, axes.data(), rank));
    if (vocabularyAxis && axes.back() != VocabularySize)
        throw std::runtime_error("Chinese next-word graph vocabulary mismatch");
}
}

struct ChineseNextWord::State {
    const OrtApi& api;
    OrtObject<OrtEnv> environment;
    OrtObject<OrtSession> session;
    OrtObject<OrtMemoryInfo> memory;
    std::array<std::string, VocabularySize> tokens;
    std::map<std::u16string, int, std::less<>> vocabulary;
    size_t longestToken = 0;

    State(const OrtApiBase* runtime, const void* model, size_t bytes, std::string_view words)
        : api(apiFor(runtime)), environment(nullptr, api.ReleaseEnv),
          session(nullptr, api.ReleaseSession), memory(nullptr, api.ReleaseMemoryInfo) {
        if (!model || bytes != ModelBytes || words.size() != VocabularyBytes)
            throw std::invalid_argument("Chinese next-word asset size mismatch");

        using Json = nlohmann::json;
        std::set<std::string> keys;
        auto validate = [&keys](int depth, Json::parse_event_t event, Json& item) {
            if (event == Json::parse_event_t::key &&
                (depth != 1 || !keys.insert(item.get<std::string>()).second))
                throw std::invalid_argument("Chinese next-word vocabulary repeats a key");
            return true;
        };
        auto json = Json::parse(words.begin(), words.end(), validate);
        if (!json.is_object() || json.size() != VocabularySize)
            throw std::invalid_argument("Chinese next-word vocabulary size mismatch");
        for (auto it = json.begin(); it != json.end(); ++it) {
            if (!it->is_number_integer())
                throw std::invalid_argument("Chinese next-word vocabulary ID is not integral");
            const auto id = it->get<int64_t>();
            const auto token = utf16(it.key());
            if (id < 0 || id >= static_cast<int64_t>(VocabularySize) || token.empty() ||
                token.size() > MaximumPositions || utf8(token) != it.key() || !tokens[id].empty())
                throw std::invalid_argument("Chinese next-word vocabulary identity mismatch");
            tokens[id] = it.key();
            if (id >= 4) {
                vocabulary.emplace(token, static_cast<int>(id));
                longestToken = std::max(longestToken, token.size());
            }
        }
        if (tokens[0] != "[PAD]" || tokens[1] != "[BOS]" ||
            tokens[2] != "[EOS]" || tokens[3] != "[UNK]")
            throw std::invalid_argument("Chinese next-word special token mismatch");

        OrtEnv* env = nullptr;
        check(api, api.CreateEnv(ORT_LOGGING_LEVEL_ERROR, "wangshu-chinese-next-word", &env));
        environment.reset(env);
        OrtSessionOptions* rawOptions = nullptr;
        check(api, api.CreateSessionOptions(&rawOptions));
        OrtObject<OrtSessionOptions> options(rawOptions, api.ReleaseSessionOptions);
        check(api, api.SetIntraOpNumThreads(options.get(), 1));
        check(api, api.SetInterOpNumThreads(options.get(), 1));
        check(api, api.SetSessionExecutionMode(options.get(), ORT_SEQUENTIAL));
        check(api, api.SetSessionGraphOptimizationLevel(options.get(), ORT_ENABLE_ALL));
        check(api, api.AddSessionConfigEntry(options.get(), "session.intra_op.allow_spinning", "0"));
        OrtSession* graph = nullptr;
        check(api, api.CreateSessionFromArray(environment.get(), model, bytes, options.get(), &graph));
        session.reset(graph);
        validateGraph();
        OrtMemoryInfo* cpu = nullptr;
        check(api, api.CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &cpu));
        memory.reset(cpu);
    }

    void validateGraph() {
        size_t inputs = 0, outputs = 0;
        check(api, api.SessionGetInputCount(session.get(), &inputs));
        check(api, api.SessionGetOutputCount(session.get(), &outputs));
        if (inputs != 1 || outputs != 1)
            throw std::runtime_error("Chinese next-word graph arity mismatch");
        OrtAllocator* allocator = nullptr;
        check(api, api.GetAllocatorWithDefaultOptions(&allocator));
        auto releaseName = [allocator](char* name) { allocator->Free(allocator, name); };
        char* input = nullptr;
        check(api, api.SessionGetInputName(session.get(), 0, allocator, &input));
        std::unique_ptr<char, decltype(releaseName)> inputName(input, releaseName);
        char* output = nullptr;
        check(api, api.SessionGetOutputName(session.get(), 0, allocator, &output));
        std::unique_ptr<char, decltype(releaseName)> outputName(output, releaseName);
        if (std::string_view(input) != "input_ids" || std::string_view(output) != "logits")
            throw std::runtime_error("Chinese next-word graph names mismatch");
        OrtTypeInfo* rawInput = nullptr;
        check(api, api.SessionGetInputTypeInfo(session.get(), 0, &rawInput));
        OrtObject<OrtTypeInfo> inputType(rawInput, api.ReleaseTypeInfo);
        OrtTypeInfo* rawOutput = nullptr;
        check(api, api.SessionGetOutputTypeInfo(session.get(), 0, &rawOutput));
        OrtObject<OrtTypeInfo> outputType(rawOutput, api.ReleaseTypeInfo);
        requireTensor(api, inputType.get(), ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, 2, false);
        requireTensor(api, outputType.get(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, 3, true);
    }

    std::vector<int64_t> encode(std::u16string_view text) const {
        // Take at most 64 Unicode code points. Within supported normal Han
        // context supplementary pairs are treated as one unknown code point.
        size_t first = text.size();
        for (size_t i = 0; first && i < MaximumPositions; ++i) {
            --first;
            if (text[first] >= 0xdc00 && text[first] <= 0xdfff && first &&
                text[first-1] >= 0xd800 && text[first-1] <= 0xdbff) --first;
        }
        text.remove_prefix(first);
        std::vector<int64_t> ids{1};
        for (size_t from = 0; from < text.size();) {
            auto sized = std::min(text.size()-from, longestToken);
            for (; sized; --sized) {
                auto match = vocabulary.find(text.substr(from, sized));
                if (match == vocabulary.end()) continue;
                ids.push_back(match->second);
                from += sized;
                break;
            }
            if (sized) continue;
            auto unit = text[from++];
            if (unit >= 0xd800 && unit <= 0xdbff && from < text.size() &&
                text[from] >= 0xdc00 && text[from] <= 0xdfff) ++from;
            ids.push_back(3);
        }
        if (ids.size() > MaximumPositions) ids.erase(ids.begin()+1, ids.end()-(MaximumPositions-1));
        return ids;
    }
};

ChineseNextWord::ChineseNextWord(const OrtApiBase* api, const void* graph, size_t size,
                                 std::string_view vocabulary)
    : state_(std::make_unique<State>(api, graph, size, vocabulary)) {}

ChineseNextWord::~ChineseNextWord() = default;

void ChineseNextWord::Cancellation::cancel() {
    std::lock_guard lock(mutex_);
    if (cancelled_) return;
    cancelled_ = true;
    if (options_) {
        OrtObject<OrtStatus> status(api_->RunOptionsSetTerminate(options_), api_->ReleaseStatus);
    }
}

bool ChineseNextWord::Cancellation::cancelled() const {
    std::lock_guard lock(mutex_);
    return cancelled_;
}

std::vector<ChineseNextWord::Prediction> ChineseNextWord::rank(
    std::u16string_view context, Cancellation* cancellation) const {
    if (cancellation && cancellation->cancelled()) return {};
    if (context.empty() || context.size() > 256 || !local_prediction::valid(context)) return {};
    auto ids = state_->encode(context);
    const auto& api = state_->api;
    const int64_t axes[] = {1, static_cast<int64_t>(ids.size())};
    OrtValue* rawInput = nullptr;
    check(api, api.CreateTensorWithDataAsOrtValue(state_->memory.get(), ids.data(),
        ids.size()*sizeof(int64_t), axes, 2, ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, &rawInput));
    OrtObject<OrtValue> input(rawInput, api.ReleaseValue);
    const OrtValue* inputs[] = {input.get()};
    const char* inputNames[] = {"input_ids"};
    const char* outputNames[] = {"logits"};
    OrtObject<OrtRunOptions> options(nullptr, api.ReleaseRunOptions);
    if (cancellation) {
        OrtRunOptions* rawOptions = nullptr;
        check(api, api.CreateRunOptions(&rawOptions));
        options.reset(rawOptions);
        std::lock_guard lock(cancellation->mutex_);
        if (cancellation->cancelled_ || cancellation->options_) return {};
        cancellation->api_ = &api;
        cancellation->options_ = options.get();
    }
    OrtValue* rawOutput = nullptr;
    OrtStatus* rawStatus = api.Run(state_->session.get(), options.get(), inputNames, inputs, 1,
        outputNames, 1, &rawOutput);
    OrtObject<OrtValue> output(rawOutput, api.ReleaseValue);
    if (cancellation) {
        std::lock_guard lock(cancellation->mutex_);
        cancellation->options_ = nullptr;
        cancellation->api_ = nullptr;
        if (cancellation->cancelled_) {
            OrtObject<OrtStatus> status(rawStatus, api.ReleaseStatus);
            return {};
        }
    }
    check(api, rawStatus);
    OrtTensorTypeAndShapeInfo* rawShape = nullptr;
    check(api, api.GetTensorTypeAndShape(output.get(), &rawShape));
    OrtObject<OrtTensorTypeAndShapeInfo> shape(rawShape, api.ReleaseTensorTypeAndShapeInfo);
    std::array<int64_t, 3> dimensions{};
    size_t count = 0;
    check(api, api.GetDimensionsCount(shape.get(), &count));
    if (count != dimensions.size()) throw std::runtime_error("Chinese next-word output rank mismatch");
    check(api, api.GetDimensions(shape.get(), dimensions.data(), count));
    if (dimensions != std::array<int64_t, 3>{1, axes[1], VocabularySize})
        throw std::runtime_error("Chinese next-word output dimensions mismatch");
    void* data = nullptr;
    check(api, api.GetTensorMutableData(output.get(), &data));
    const auto* logits = static_cast<const float*>(data)+(ids.size()-1)*VocabularySize;
    if (!std::all_of(logits, logits+VocabularySize, [](float value) { return std::isfinite(value); }))
        throw std::runtime_error("Chinese next-word output contains invalid scores");
    std::array<int, VocabularySize-4> order;
    std::iota(order.begin(), order.end(), 4);
    std::partial_sort(order.begin(), order.begin()+RankLimit, order.end(), [logits](int a, int b) {
        return logits[a] == logits[b] ? a < b : logits[a] > logits[b];
    });
    std::vector<Prediction> ranked;
    ranked.reserve(RankLimit);
    for (size_t i = 0; i < RankLimit; ++i) {
        const int id = order[i];
        ranked.push_back({id, logits[id], state_->tokens[id]});
    }
    return ranked;
}

std::vector<Candidate> addChineseNextWords(const std::vector<Candidate>& baseline,
    const std::string& before, const std::string& after, const ChineseNextWord& model,
    ChineseNextWord::Cancellation* cancellation) {
    constexpr size_t displayLimit = 8;
    if (baseline.empty() || baseline.size() >= displayLimit ||
        !std::all_of(baseline.begin(), baseline.end(), [](const Candidate& candidate) {
            return completion(candidate) || candidate.annotation == "语料下一词";
        })) return baseline;
    const auto left = utf16(before), right = utf16(after);
    if (utf8(left) != before || utf8(right) != after) return baseline;
    const auto line = local_prediction::eligibleLine(left, right, 4);
    if (line.empty() || !local_prediction::han(line.back())) return baseline;

    std::vector<Candidate> additions;
    std::set<std::string> seen;
    for (const auto& candidate : baseline) seen.insert(candidate.text);
    const size_t available = std::min(NextWordLimit, displayLimit - baseline.size());
    for (const auto& prediction : model.rank(line, cancellation)) {
        if (additions.size() == available) break;
        const auto word = utf16(prediction.token);
        if (!hanWord(word) || local_prediction::duplicate(word, right)) continue;
        if (seen.insert(prediction.token).second)
            additions.push_back({prediction.token, "模型下一词", 0});
    }
    if (additions.empty()) return baseline;
    // Keep the lead from each existing lane visible when both are present.
    // All later baseline choices retain their order and remain selectable.
    const size_t pinned = baseline.size() > 1 &&
        completion(baseline[0]) != completion(baseline[1]) ? 2 : 1;
    std::vector<Candidate> display(baseline.begin(), baseline.begin() + pinned);
    display.reserve(baseline.size() + additions.size());
    size_t nextBase = pinned;
    for (auto& addition : additions) {
        display.push_back(std::move(addition));
        if (nextBase < baseline.size()) display.push_back(baseline[nextBase++]);
    }
    display.insert(display.end(), baseline.begin() + nextBase, baseline.end());
    return display;
}
}  // namespace wangshu
