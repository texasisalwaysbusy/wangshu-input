#include "chinese_next_word.h"
#include "nlohmann/json.hpp"
#include <onnxruntime_c_api.h>
#include <windows.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

static std::string readFile(const wchar_t* path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("test input unavailable");
    return std::string(std::istreambuf_iterator<char>(input), {});
}

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

static Json checks(const OrtApiBase* api, const std::string& graph, const std::string& vocabulary,
                   const wangshu::ChineseNextWord& model) {
    int rejected = 0;
    auto invalid = [&](const OrtApiBase* runtime, size_t bytes, const std::string& words) {
        try {
            wangshu::ChineseNextWord bad(runtime, graph.data(), bytes, words);
        } catch (const std::exception&) {
            ++rejected;
        }
    };
    invalid(nullptr, graph.size(), vocabulary);
    invalid(api, graph.size()-1, vocabulary);
    invalid(api, graph.size(), vocabulary.substr(1));
    auto repeated = vocabulary;
    auto position = repeated.find("[EOS]");
    require(position != std::string::npos, "fixture EOS missing");
    repeated.replace(position, 5, "[BOS]");
    invalid(api, graph.size(), repeated);
    require(rejected == 4, "invalid runtime or assets accepted");

    std::vector<wangshu::Candidate> base{{"中", "词典补全", 27}, {"的", "语料下一词", 10}};
    auto suppressed = [&](const std::string& before, const std::string& after) {
        auto result = wangshu::addChineseNextWords(base, before, after, model);
        require(result.size() == 2 && result[0].text == "中" && result[0].score == 27 &&
            result[1].text == "的" && result[1].score == 10, "guarded query changed baseline");
    };
    suppressed("我在北京", "中文");
    suppressed("https://example.org 北京", "");
    suppressed("编号20 北京", "");
    suppressed("我在北京 ab", "");
    suppressed(std::string("\xed\xa0\x80"), "");
    auto ranked = model.rank(u"我在北京");
    require(!ranked.empty(), "control result empty");
    const auto result = wangshu::addChineseNextWords(base, "我在北京", "，做", model);
    require(result.size()>base.size() && result[0].text=="中" && result[0].score==27 &&
        result[1].text=="的" && result[1].annotation=="语料下一词" && result[1].score==10 &&
        std::none_of(result.begin(), result.end(), [](const auto& entry) { return entry.text == "做"; }),
        "enhancement removed a base row or included a right-side duplicate");
    auto full = base;
    for (const auto* word : {"天", "地", "春", "夏", "秋", "冬"})
        full.push_back({word,"语料下一词",11});
    const auto unchanged = wangshu::addChineseNextWords(full, "我在北京", "", model);
    const auto same = [](const auto& a, const auto& b){
        return a.text==b.text && a.annotation==b.annotation && a.score==b.score;
    };
    require(unchanged.size()==8 && std::equal(full.begin(),full.end(),unchanged.begin(),same),
        "enhancement replaced a row in a full base display");
    auto example = wangshu::addChineseNextWords({{"看书", "本地例句", 0}}, "我在北京", "", model);
    require(example.size() == 1 && example.front().text == "看书", "finite example changed");
    require(model.rank(u"").empty() && model.rank(std::u16string(257, u'中')).empty() &&
        model.rank(std::u16string(1, char16_t(0xd800))).empty(), "invalid context accepted");
    return Json{{"rejected_assets", rejected}, {"guarded_contexts", 7}, {"invalid_contexts", 3},
        {"basis_retention", "PASS"}, {"full_base_retention", "PASS"}};
}

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc == 6, "runtime.dll model.onnx vocabulary.json data-dir query.jsonl required");
        HMODULE runtime = LoadLibraryExW(argv[1], nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        require(runtime != nullptr, "runtime library unavailable");
        const auto getApi = reinterpret_cast<const OrtApiBase*(ORT_API_CALL*)()>(
            GetProcAddress(runtime, "OrtGetApiBase"));
        require(getApi != nullptr, "runtime entry missing");
        const OrtApiBase* api = getApi();
        const auto graph = readFile(argv[2]), vocabulary = readFile(argv[3]);
        const auto dataPath = std::wstring_view(argv[4]);
        auto begin = Clock::now();
        {
            wangshu::ChineseNextWord model(api, graph.data(), graph.size(), vocabulary);
            std::cerr << "init_ms " << std::chrono::duration<double, std::milli>(Clock::now()-begin).count() << "\n";
            std::cerr << checks(api, graph, vocabulary, model).dump() << "\n";
            wangshu::Engine engine;
            const std::u16string dir(dataPath.begin(), dataPath.end());
            require(engine.load(wangshu::utf8(dir)), "test dictionary load failed");
            std::ifstream inputs(argv[5], std::ios::binary);
            require(static_cast<bool>(inputs), "queries unavailable");
            std::string line;
            while (std::getline(inputs, line)) {
                const auto q = Json::parse(line);
                const auto before = q.at("before").get<std::string>();
                const auto base = engine.predictForDisplay(before, "");
                const auto ranked = model.rank(wangshu::utf16(before));
                const auto start = Clock::now();
                const auto merged = wangshu::addChineseNextWords(base, before, "", model);
                const auto ms = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
                Json raw = Json::array(), display = Json::array();
                for (const auto& token : ranked) raw.push_back({token.id, token.logit});
                for (const auto& candidate : merged) display.push_back(candidate.text);
                std::cout << Json{{"id", q.at("id")}, {"raw", raw}, {"display", display},
                                  {"query_ms", ms}}.dump() << "\n";
            }
            require(inputs.eof(), "cannot finish reading queries");
        }
        FreeLibrary(runtime);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
