#include "../core/local_predictions.h"
#include <iostream>
#include <set>
#include <stdexcept>

namespace lp = wangshu::local_prediction;

int main() {
    const auto& index = lp::exampleIndex();
    const auto& examples = lp::examples();
    if (index.rows.size() != examples.size()) throw std::runtime_error("row count");

    std::set<std::pair<uint32_t, size_t>> expected;
    for (size_t i = 0; i < examples.size(); ++i) {
        std::u16string text;
        std::vector<size_t> cuts{0};
        for (const auto& unit : examples[i].units) {
            text += unit;
            cuts.push_back(text.size());
        }
        if (index.rows[i].text != text || index.rows[i].offsets != cuts)
            throw std::runtime_error("compiled unit boundaries");

        for (size_t end = 2; end < text.size(); ++end) {
            const auto high = static_cast<uint32_t>(lp::fold(text[end - 2]));
            const auto low = static_cast<uint32_t>(lp::fold(text[end - 1]));
            expected.emplace((high << 16) | low, i);
        }
    }
    if (!std::equal(expected.begin(), expected.end(), index.endings.begin(), index.endings.end()))
        throw std::runtime_error("missing, repeated or out-of-order row");
    if (lp::endingKey(u'A', u'\u2019') != lp::endingKey(u'a', u'\''))
        throw std::runtime_error("folded lookup");

    bool matched = false;
    const auto filtered = lp::suggest(u"I would ", u" LIKE", true, 4, &matched);
    if (!matched || !filtered.empty()) throw std::runtime_error("existing text must suppress fallback");
    matched = false;
    const auto invalid = lp::suggest(u"unsafe/今天", {}, false, 4, &matched);
    if (matched || !invalid.empty()) throw std::runtime_error("unsafe input");
    std::cout << "PASS " << examples.size() << " rows, " << expected.size()
              << " endings, folding and fallback guards\n";
    return 0;
}
