#include "../core/context_predictions.h"
#include <chrono>
#include <iostream>
#include <set>

using namespace wangshu::context_prediction;
using Rows = std::vector<Result>;

// Reference order before bounded extraction, independent of heap layout.
static void reference(std::u16string_view prefix, std::u16string_view after,
                      bool caps, size_t limit, Rows& rows) {
    auto it = std::lower_bound(std::begin(englishWords), std::end(englishWords), prefix,
        [](const Word& w, std::u16string_view p) { return text(w.text) < p; });
    std::vector<Word> words;
    for (; it != std::end(englishWords) && startsWith(text(it->text), prefix); ++it)
        if (text(it->text).size() > prefix.size()) words.push_back(*it);
    std::stable_sort(words.begin(), words.end(),
        [](Word a, Word b) { return a.count > b.count; });
    for (auto w : words) {
        if (rows.size() == limit) break;
        append(rows, std::u16string(text(w.text).substr(prefix.size())), w.count, true, after, caps);
    }
}

int main() {
    std::set<std::u16string_view> prefixes;
    for (auto w : englishWords) {
        auto word = text(w.text);
        for (size_t i = 2; i <= word.size() && i < 24; ++i)
            prefixes.insert(word.substr(0, i));
    }
    size_t cases = 0;
    for (auto p : prefixes) {
        Rows top;
        reference(p, {}, false, 8, top);
        for (size_t limit = 1; limit <= 8; ++limit) {
            for (bool filtered : {false, true}) {
                Rows expected;
                std::u16string after;
                if (filtered && !top.empty()) after = top.front().suffix + u" ";
                if (filtered && limit > 1 && top.size() > 1)
                    expected.push_back({top[1].suffix, 99999, true});
                Rows actual = expected;
                reference(p, after, filtered, limit, expected);
                completeEnglish(p, after, filtered, limit, actual);
                if (!std::equal(expected.begin(), expected.end(), actual.begin(), actual.end(),
                        [](const Result& a, const Result& b) {
                            return a.suffix == b.suffix && a.count == b.count && a.partial == b.partial;
                        })) {
                    std::cerr << "Mismatch at prefix index " << cases / 16 << " limit " << limit
                              << " filtered " << filtered << '\n';
                    return 1;
                }
                ++cases;
            }
        }
    }
    std::cout << prefixes.size() << " prefixes, " << cases << " matching cases\n";
    std::vector<std::u16string_view> shortPrefixes;
    for (auto p : prefixes)
        if (p.size() == 2) shortPrefixes.push_back(p);
    for (auto fn : {reference, completeEnglish, completeEnglish, reference}) {
        auto start = std::chrono::steady_clock::now();
        size_t total = 0;
        for (int pass = 0; pass < 100; ++pass) {
            for (auto p : shortPrefixes) {
                Rows rows;
                fn(p, {}, false, 8, rows);
                total += rows.size();
            }
        }
        std::cout << (fn == reference ? "reference" : "production") << " rows=" << total
                  << " us=" << std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now() - start).count() << '\n';
    }
}
