#pragma once
#include "local_predictions.h"
#include <cstdint>
#include <iterator>
#include <utility>

namespace wangshu::context_prediction {
struct Word { uint32_t text; uint16_t count; };
struct Transition { uint32_t key, text; uint16_t count; bool partial; };
struct Result { std::u16string suffix; int count; bool partial; };
enum class ChineseGroup { Any, Completion, NextWord };

#include "context_prediction_data.inc"

inline std::u16string_view text(uint32_t reference) {
    const auto offset = reference >> 6;
    return {textChunks[offset / textChunkSize] + offset % textChunkSize, reference & 63};
}

inline bool startsWith(std::u16string_view value, std::u16string_view prefix) {
    return value.substr(0, prefix.size()) == prefix;
}

inline void append(std::vector<Result>& result, std::u16string value, int count, bool partial,
                   std::u16string_view after, bool uppercase) {
    if (uppercase) {
        for (auto& c : value)
            if (c >= u'a' && c <= u'z') c -= 32;
    }
    if (local_prediction::duplicate(value, after, partial)) return;
    if (std::none_of(result.begin(), result.end(), [&](const Result& row) {
            return local_prediction::equalFold(row.suffix, value);
        })) {
        result.push_back({std::move(value), count, partial});
    }
}

template<size_t N>
inline void fromContext(const Transition (&table)[N], std::u16string_view key,
                        std::u16string_view prefix, std::u16string_view after,
                        bool uppercase, size_t limit, std::vector<Result>& result,
                        ChineseGroup group = ChineseGroup::Any) {
    auto row = std::lower_bound(std::begin(table), std::end(table), key,
        [](const Transition& entry, std::u16string_view needle) { return text(entry.key) < needle; });
    for (; row != std::end(table) && text(row->key) == key && result.size() < limit; ++row) {
        if (group != ChineseGroup::Any && row->partial != (group == ChineseGroup::Completion))
            continue;
        auto word = text(row->text);
        if (word.size() <= prefix.size() || !startsWith(word, prefix)) continue;
        std::u16string suffix(word.substr(prefix.size()));
        if (prefix.empty() && (suffix == u"i" || startsWith(suffix, u"i'"))) suffix[0] = u'I';
        append(result, std::move(suffix), row->count, row->partial || !prefix.empty(), after, uppercase);
    }
}

inline std::vector<Result> chinese(std::u16string_view line, std::u16string_view after, size_t limit,
                                   ChineseGroup group = ChineseGroup::Any) {
    size_t length = 0;
    while (length < line.size() && length < 6 && local_prediction::han(line[line.size() - length - 1]))
        ++length;
    std::vector<Result> result;
    for (; length >= 2 && result.empty(); --length) {
        fromContext(chineseContexts, line.substr(line.size() - length), {}, after, false, limit, result, group);
    }
    return result;
}

inline bool englishCharacter(char16_t value) {
    return local_prediction::letter(value) || value == u'\'' || value == u'’';
}

inline std::u16string_view previousWord(std::u16string_view& line) {
    if (line.empty() || line.back() != u' ') return {};
    const auto end = line.find_last_not_of(u' ');
    if (end == std::u16string_view::npos) return {};
    size_t start = end + 1;
    while (start && englishCharacter(line[start - 1])) --start;
    const auto word = line.substr(start, end + 1 - start);
    if (word.empty() || word.size() > 24 || !local_prediction::letter(word.front()) ||
        !local_prediction::letter(word.back())) return {};
    line = line.substr(0, start);
    return word;
}

inline std::u16string englishKey(std::u16string_view word) {
    std::u16string key(word);
    for (auto& c : key) c = local_prediction::fold(c);
    return key;
}

inline uint16_t englishWordId(std::u16string_view word) {
    if (word.empty()) return 0;
    const auto key = englishKey(word);
    auto item = std::lower_bound(std::begin(englishWords), std::end(englishWords), key,
        [](const Word& entry, std::u16string_view needle) { return text(entry.text) < needle; });
    if (item == std::end(englishWords) || text(item->text) != key) return 0;
    return static_cast<uint16_t>(item - std::begin(englishWords) + 1);
}

#include "english_prefix_data.inc"
static_assert(std::size(englishPrefixOffsets) == std::size(englishPrefixKeys) + 1);
static_assert(sizeof(englishPrefixKeys) + sizeof(englishPrefixOffsets) + sizeof(englishPrefixRows)
              <= 640000, "English prefix index exceeded its offline byte budget");

// The generator limits the table to fewer than 131072 entries. Offsets
// increase monotonically and therefore wrap at most once, even at the end.
inline constexpr size_t englishPrefixOffset(size_t group) {
    return englishPrefixOffsets[group] + (group >= englishPrefixWrap ? 65536u : 0u);
}
static_assert(englishPrefixOffset(std::size(englishPrefixKeys)) == std::size(englishPrefixRows));

inline void completeEnglishPrefix(uint16_t older, uint16_t previous, std::u16string_view prefix,
                                   std::u16string_view after, bool uppercase,
                                   size_t limit, std::vector<Result>& result) {
    // Rows group by the two word IDs. Within a group they sort by decreasing
    // sentence frequency and lexical word ID. At most two match each initial.
    const uint32_t pair = (static_cast<uint32_t>(older) << 16) | previous;
    const auto begin = std::begin(englishPrefixKeys);
    const auto end = std::end(englishPrefixKeys);
    const auto match = std::lower_bound(begin, end, pair);
    if (match == end || *match != pair) return;
    const auto group = static_cast<size_t>(match - begin);
    const auto stop = englishPrefixOffset(group + 1);
    for (auto index = englishPrefixOffset(group); index < stop && result.size() < limit; ++index) {
        const auto row = englishPrefixRows[index];
        const auto id = static_cast<uint16_t>(row);
        const auto word = text(englishWords[id - 1].text);
        if (word.size() <= prefix.size() || !startsWith(word, prefix)) continue;
        const int count = 65535 - static_cast<uint16_t>(row >> 16);
        append(result, std::u16string(word.substr(prefix.size())), count, true, after, uppercase);
    }
}

inline void fromEnglishContext(uint64_t key, std::u16string_view prefix,
                               std::u16string_view after, bool uppercase,
                               size_t limit, std::vector<Result>& result) {
    const auto end = std::end(englishContextKeys);
    const auto match = std::lower_bound(std::begin(englishContextKeys), end, key);
    if (match == end || *match != key) return;
    const auto group = match - std::begin(englishContextKeys);
    for (auto index = englishContextOffsets[group];
         index < englishContextOffsets[group + 1] && result.size() < limit; ++index) {
        const auto packed = englishContextRows[index];
        const auto& entry = englishWords[(packed & 65535u) - 1];
        const auto word = text(entry.text);
        if (word.size() <= prefix.size() || !startsWith(word, prefix)) continue;
        std::u16string suffix(word.substr(prefix.size()));
        if (prefix.empty() && (suffix == u"i" || startsWith(suffix, u"i'"))) suffix[0] = u'I';
        append(result, std::move(suffix), static_cast<int>(packed >> 16), !prefix.empty(), after, uppercase);
    }
}

inline bool allCaps(std::u16string_view value) {
    size_t uppercase = 0;
    for (auto c : value) {
        if (c >= u'a' && c <= u'z') return false;
        uppercase += c >= u'A' && c <= u'Z';
    }
    return uppercase >= 2;
}

inline void completeEnglish(std::u16string_view prefix, std::u16string_view after,
                            bool uppercase, size_t limit, std::vector<Result>& result) {
    auto row = std::lower_bound(std::begin(englishWords), std::end(englishWords), prefix,
        [](const Word& entry, std::u16string_view needle) { return text(entry.text) < needle; });
    std::vector<const Word*> matches;
    for (; row != std::end(englishWords) && startsWith(text(row->text), prefix); ++row)
        if (text(row->text).size() > prefix.size()) matches.push_back(row);
    // All pointers belong to englishWords. Earlier rows win frequency ties.
    // Pull another word only if a slot remains after context and caret filtering.
    const auto lowerPriority = [](const Word* a, const Word* b) {
        return a->count != b->count ? a->count < b->count : a > b;
    };
    std::make_heap(matches.begin(), matches.end(), lowerPriority);
    while (!matches.empty() && result.size() < limit) {
        const auto* match = matches.front();
        append(result, std::u16string(text(match->text).substr(prefix.size())),
               match->count, true, after, uppercase);
        if (result.size() == limit) break;
        std::pop_heap(matches.begin(), matches.end(), lowerPriority);
        matches.pop_back();
    }
}

namespace long_english {
inline void extendInitial(std::u16string_view earlier, uint16_t oldest, uint16_t middle, uint16_t last,
                          std::u16string_view prefix, size_t limit, std::vector<Result>& result);
inline std::vector<Result> rerank(std::u16string_view line, std::vector<Result> baseline, size_t limit);
}

inline std::vector<Result> english(std::u16string_view line, std::u16string_view after, size_t limit,
                                   bool allowAdjacentFallback = true) {
    std::u16string_view preceding = line;
    std::u16string_view typed;
    if (line.back() != u' ') {
        size_t start = line.size();
        while (start && englishCharacter(line[start - 1])) --start;
        typed = line.substr(start);
        if (typed.empty() || typed.size() >= 24 || !local_prediction::letter(typed.front()) ||
            !local_prediction::boundary(line, start)) return {};
        preceding = line.substr(0, start);
    }
    const auto previous = previousWord(preceding);
    const auto older = previousWord(preceding);
    const auto oldest = previousWord(preceding);
    const auto prefix = englishKey(typed);
    const bool uppercase = allCaps(typed.empty() ? line : typed);
    std::vector<Result> result;
    const auto last = englishWordId(previous);
    const auto middle = last ? englishWordId(older) : 0;
    const auto first = middle ? englishWordId(oldest) : 0;
    // Use the same short context when reconstructing the first keystroke.
    // Matching longer prefixes keep the established context order.
    auto shortMatches = [&](std::u16string_view search, bool caps, std::vector<Result>& list) {
        if (!middle) return;
        const uint64_t key = (static_cast<uint64_t>(middle) << 16) | last;
        if (first)
            fromEnglishContext((static_cast<uint64_t>(first) << 32) | key, search, after,
                               caps, limit, list);
        if (list.size() < limit) fromEnglishContext(key, search, after, caps, limit, list);
        if (!search.empty() && list.size() < limit)
            completeEnglishPrefix(middle, last, search, after, caps, limit, list);
    };
    auto initialMatches = [&](std::vector<Result>& list) {
        auto initial = std::u16string_view(prefix).substr(0, 1);
        shortMatches(initial, false, list);
        if (first && after.empty() && list.empty())
            fromEnglishContext(last, initial, after, false, limit, list);
        const size_t original = list.size();
        if (first && after.empty() && list.size() < limit) {
            long_english::extendInitial(preceding, first, middle, last, initial, limit, list);
            // Zero is never a vocabulary ID. Use its adjacent-word group only
            // for an empty English list, outside the numeric panel.
            if (allowAdjacentFallback && list.empty())
                completeEnglishPrefix(0, last, initial, {}, false, limit, list);
        }
        return original;
    };
    if (typed.size() == 1) {
        initialMatches(result);
        return result;
    }
    shortMatches(prefix, uppercase, result);
    if (last && result.size() < limit) fromEnglishContext(last, prefix, after, uppercase, limit, result);
    if (first && after.empty() && prefix.size() > 1 && result.size() < limit) {
        // Carry only the new initial alternatives ahead of generic matches.
        // Recompute them from this text, without retaining editor state.
        std::vector<Result> initial;
        const auto original = initialMatches(initial);
        const auto continuation = std::u16string_view(prefix).substr(1);
        for (size_t i = original; i < initial.size() && result.size() < limit; ++i) {
            const auto& item = initial[i];
            if (item.suffix.size() <= continuation.size() || !startsWith(item.suffix, continuation)) continue;
            append(result, item.suffix.substr(continuation.size()), item.count, true, after, uppercase);
        }
    }
    if (!prefix.empty() && result.size() < limit)
        completeEnglish(prefix, after, uppercase, limit, result);
    // A single terminal period has no following word to suppress.
    // Keep the ordinary duplicate filter for all other nonempty right contexts.
    if (prefix.empty() && (after.empty() || after == u".")) {
        return long_english::rerank(line, std::move(result), limit);
    }
    return result;
}
}

#include "long_english_prediction.h"
