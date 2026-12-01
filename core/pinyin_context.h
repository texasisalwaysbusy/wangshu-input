#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace wangshu::pinyin {
struct CharacterPair {
    uint32_t key;
    uint16_t weight;
};

#include "pinyin_context_data.inc"

inline int adjacentCharacterBonus(char16_t first, char16_t second) {
    const auto key = (static_cast<uint32_t>(first) << 16) | static_cast<uint32_t>(second);
    const auto end = std::end(characterPairs);
    const auto pair = std::lower_bound(std::begin(characterPairs), end, key,
        [](const CharacterPair& entry, uint32_t value) { return entry.key < value; });
    return pair != end && pair->key == key ? pair->weight * 5 / 2 : 0;
}
}
