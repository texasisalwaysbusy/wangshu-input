#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Bounded continuation of explicitly saved phrases. Only an untyped suffix
// may be offered, never a replacement or a reconstruction of the document.
namespace wangshu::phrase_association {
namespace detail {
using View = std::wstring_view;
constexpr size_t maxPhrase = 128;
constexpr size_t maxOutput = 32;

inline bool letter(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}
inline wchar_t fold(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? c + 32 : c;
}
inline bool begins(View text, View prefix) {
    return text.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), text.begin(),
                      [](wchar_t a, wchar_t b) { return fold(a) == fold(b); });
}
inline bool separator(wchar_t c) {
    return View(L" \t\r\n\u3000,!?;，。！？；、…").find(c) != View::npos;
}
inline bool prose(View line, View after) {
    if (!after.empty() && !separator(after.front())) return false;
    if (line.find_first_of(L"@/\\_`=<>[]{}():|&+$#%*^~") != View::npos) return false;
    auto token = line.find_last_of(L" \t\u3000");
    return line.find(L'.', token == View::npos ? 0 : token + 1) == View::npos;
}
inline bool englishPhrase(View text) {
    bool lastLetter = false;
    for (auto c : text) {
        if (letter(c)) {
            lastLetter = true;
        } else if (lastLetter && (c == L'\'' || c == L' ')) {
            lastLetter = false;
        } else {
            return false;
        }
    }
    return lastLetter;
}

// Count whole Han characters, including supplementary pairs on Windows.
// A dangling surrogate or a non-Han scalar makes the entire input ineligible.
inline size_t hanCount(View text) {
    size_t count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        uint32_t cp = text[i];
        if (cp >= 0xd800 && cp <= 0xdbff) {
            if (++i == text.size() || text[i] < 0xdc00 || text[i] > 0xdfff) return 0;
            cp = 0x10000 + (cp - 0xd800) * 1024 + (text[i] - 0xdc00);
        }
        // Same accepted scalar ranges as core/pinyin_composition.h.
        const bool han = (cp >= 0x3400 && cp <= 0x4dbf) || (cp >= 0x4e00 && cp <= 0x9fff) ||
            (cp >= 0xf900 && cp <= 0xfa6d) || (cp >= 0xfa70 && cp <= 0xfad9) ||
            (cp >= 0x20000 && cp <= 0x2a6df) ||
            (cp >= 0x2a700 && cp <= 0x2b81d) || (cp >= 0x2b820 && cp <= 0x2cead) ||
            (cp >= 0x2ceb0 && cp <= 0x2ebe0) || (cp >= 0x2ebf0 && cp <= 0x2ee5d) ||
            (cp >= 0x2f800 && cp <= 0x2fa1d) || (cp >= 0x30000 && cp <= 0x3134a) ||
            (cp >= 0x31350 && cp <= 0x33479);
        if (!han) return 0;
        ++count;
    }
    return count;
}

inline std::wstring completion(View prefix, View phrase, View after, bool english) {
    auto suffix = phrase.substr(prefix.size());
    auto completed = phrase;
    bool upper = false;
    bool lower = false;
    if (english) {
        if (suffix.front() == L' ') return {};
        const auto cut = prefix.find_last_of(L' ');
        const auto start = cut == View::npos ? 0 : cut + 1;
        const bool next = prefix.back() == L' ';
        const auto typed = next ? prefix : prefix.substr(start);
        if (!next && std::count_if(typed.begin(), typed.end(), letter) < 2) return {};
        const auto stop = phrase.find(L' ', prefix.size());
        completed = phrase.substr(start, stop - start);
        suffix = phrase.substr(prefix.size(), stop - prefix.size());
        upper = std::none_of(typed.begin(), typed.end(), [](wchar_t c) {
            return c >= L'a' && c <= L'z';
        });
        lower = !next && !upper && std::none_of(typed.begin() + 1, typed.end(), [](wchar_t c) {
            return c >= L'A' && c <= L'Z';
        });
    } else if (hanCount(prefix) < 2) {
        return {};
    }
    if (suffix.empty() || suffix.size() > maxOutput ||
        begins(after, suffix) || begins(after, completed)) return {};
    std::wstring value(suffix);
    if (upper) {
        for (auto& c : value) if (c >= L'a' && c <= L'z') c -= 32;
    } else if (lower) {
        for (auto& c : value) c = fold(c);
    }
    return value;
}
}  // namespace detail

inline std::optional<std::wstring> suggest(std::wstring_view text, size_t caret,
                                           const std::vector<std::wstring>& phrases) {
    using namespace detail;
    if (!caret || caret > text.size() || text.size() > 1024 || phrases.size() > 2000) return {};
    auto line = text.substr(0, caret);
    const auto split = line.find_last_of(L"\r\n");
    if (split != View::npos) line.remove_prefix(split + 1);
    auto after = text.substr(caret);
    const bool middle = !after.empty();
    if (line.size() < 2 || !prose(line, after)) return {};
    while (!after.empty() && separator(after.front())) after.remove_prefix(1);

    size_t bestPrefix = 1;
    std::optional<std::wstring> best;
    for (const auto& saved : phrases) {
        const View phrase(saved);
        if (phrase.size() <= bestPrefix + 1 || phrase.size() > maxPhrase) continue;
        if (line.size() >= phrase.size() && begins(line.substr(line.size() - phrase.size()), phrase)) continue;
        const bool english = englishPhrase(phrase);
        if (!english && hanCount(phrase) < 3) continue;

        // Linear-time suffix/prefix matching. Scanning only the last possible
        // prefix length cannot create a word boundary: check the original line.
        std::array<size_t, maxPhrase> fallback{};
        auto advance = [&](size_t n, wchar_t c) {
            while (n && fold(phrase[n]) != fold(c)) n = fallback[n - 1];
            return n + (fold(phrase[n]) == fold(c));
        };
        for (size_t i = 1; i < phrase.size(); ++i) fallback[i] = advance(fallback[i-1], phrase[i]);
        size_t matched = 0;
        for (auto c : line.substr(line.size() - std::min(line.size(), phrase.size() - 1)))
            matched = advance(matched, c);
        for (; matched > bestPrefix; matched = fallback[matched - 1]) {
            const auto start = line.size() - matched;
            if ((english || middle) && start && !separator(line[start-1])) continue;
            auto suffix = completion(line.substr(start), phrase, after, english);
            // Never use a shorter overlap to bypass a duplicate or a complete word.
            bestPrefix = matched;
            if (suffix.empty()) best.reset();
            else best = std::move(suffix);
            break;
        }
    }
    return best;
}
}  // namespace wangshu::phrase_association
