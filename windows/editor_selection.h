#pragma once

#include "grapheme_backspace.h"

namespace wangshu::editor_selection {
struct Position {
    size_t start = 0, end = 0;
    TfActiveSelEnd active = TF_AE_NONE;

    size_t caret() const { return active == TF_AE_START ? start : end; }
    size_t anchor() const { return active == TF_AE_START ? end : start; }
    bool operator==(const Position& other) const {
        return start == other.start && end == other.end && active == other.active;
    }
};

struct Snapshot {
    std::wstring text;
    Position position;
    bool operator==(const Snapshot& other) const {
        return position == other.position && text == other.text;
    }
};

inline voice_position::Range selection(ITfContext* context, TfEditCookie cookie, TF_SELECTIONSTYLE& style) {
    return voice_position::singleSelection(context, cookie, &style);
}

inline bool sameSelection(ITfContext* context, TfEditCookie cookie, ITfRange* expected, Position position) {
    TF_SELECTIONSTYLE style{};
    auto current = selection(context, cookie, style);
    LONG left = 1, right = 1;
    return current && (position.start == position.end || style.ase == position.active) &&
        current->CompareStart(cookie, expected, TF_ANCHOR_START, &left) == S_OK && !left &&
        current->CompareEnd(cookie, expected, TF_ANCHOR_END, &right) == S_OK && !right;
}

template<class Allowed>
inline std::optional<Snapshot> capture(ITfContext* context, TfEditCookie cookie, Allowed allowed) {
    TF_SELECTIONSTYLE style{};
    auto selected = selection(context, cookie, style);
    if (!selected) return {};
    ITfRange* raw = nullptr;
    const auto startResult = context->GetStart(cookie, &raw);
    voice_position::Range start(raw), full;
    if (startResult != S_OK || !start || FAILED(voice_position::clone(start.get(), full))) return {};
    LONG before = 0;
    if (selected->CompareStart(cookie, start.get(), TF_ANCHOR_START, &before) != S_OK || before < 0 ||
        start->ShiftEndToRange(cookie, selected.get(), TF_ANCHOR_START) != S_OK) return {};
    Snapshot value;
    std::wstring prefix, highlighted;
    if (FAILED(voice_position::readChecked(cookie, start.get(), prefix, false, allowed)) ||
        FAILED(voice_position::readChecked(cookie, selected.get(), highlighted, false, allowed))) return {};

    // Prefix and selection reads may reenter the host and change the suffix.
    // Obtain the current end and read the full text last, including that suffix.
    raw = nullptr;
    const auto endResult = context->GetEnd(cookie, &raw);
    voice_position::Range end(raw);
    LONG after = 0;
    if (endResult != S_OK || !end ||
        selected->CompareEnd(cookie, end.get(), TF_ANCHOR_END, &after) != S_OK || after > 0 ||
        full->ShiftEndToRange(cookie, end.get(), TF_ANCHOR_END) != S_OK ||
        FAILED(voice_position::readChecked(cookie, full.get(), value.text, false, allowed))) return {};
    const size_t right = prefix.size() + highlighted.size();
    if (right > value.text.size() || value.text.compare(0, prefix.size(), prefix) != 0 ||
        value.text.compare(prefix.size(), highlighted.size(), highlighted) != 0) return {};
    if (!highlighted.empty() && style.ase != TF_AE_START && style.ase != TF_AE_END) return {};
    value.position = {prefix.size(), right, highlighted.empty() ? TF_AE_NONE : style.ase};
    if (!allowed() || !sameSelection(context, cookie, selected.get(), value.position)) return {};
    return value;
}

inline voice_position::Range makeRange(ITfContext* context, TfEditCookie cookie, Position position) {
    ITfRange* raw = nullptr;
    const auto result = context->GetStart(cookie, &raw);
    voice_position::Range range(raw);
    if (result != S_OK || !range) return {};
    const auto start = static_cast<LONG>(position.start), end = static_cast<LONG>(position.end);
    LONG moved = 0;
    if (end && (range->ShiftEnd(cookie, end, &moved, nullptr) != S_OK || moved != end)) return {};
    if (start && (range->ShiftStart(cookie, start, &moved, nullptr) != S_OK || moved != start)) return {};
    return range;
}

inline Position destination(const std::vector<size_t>& boundaries, Position before, WPARAM key, bool extend) {
    size_t next = before.caret();
    if (key == VK_HOME) next = boundaries.front();
    else if (key == VK_END) next = boundaries.back();
    else if (key == VK_LEFT || key == VK_RIGHT) {
        if (!extend && before.start != before.end)
            next = key == VK_LEFT ? before.start : before.end;
        else {
            const auto at = std::lower_bound(boundaries.begin(), boundaries.end(), next);
            if (key == VK_LEFT && at != boundaries.begin()) next = *std::prev(at);
            if (key == VK_RIGHT && at != boundaries.end() && std::next(at) != boundaries.end())
                next = *std::next(at);
        }
    }
    const auto anchor = extend ? before.anchor() : next;
    return {std::min(next, anchor), std::max(next, anchor),
            next == anchor ? TF_AE_NONE : next < anchor ? TF_AE_START : TF_AE_END};
}
}
