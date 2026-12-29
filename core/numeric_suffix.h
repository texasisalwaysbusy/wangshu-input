#pragma once

#include "local_predictions.h"

namespace wangshu::numeric_suffix {

inline std::u16string_view trimLeadingSpace(std::u16string_view text) {
    const auto first = text.find_first_not_of(u" \t");
    return first == std::u16string_view::npos ? std::u16string_view{} : text.substr(first);
}

inline bool take(std::u16string_view& text, char16_t expected) {
    if (text.empty() || text.front() != expected) return false;
    text.remove_prefix(1);
    return true;
}

inline int component(std::u16string_view& text, size_t minDigits, size_t maxDigits, int low, int high) {
    size_t digits = 0;
    int value = 0;
    while (!text.empty() && text.front() >= u'0' && text.front() <= u'9') {
        if (++digits > maxDigits) return -1;
        value = value * 10 + text.front() - u'0';
        text.remove_prefix(1);
    }
    return digits >= minDigits && value >= low && value <= high ? value : -1;
}

inline int daysInMonth(int year, int month) {
    constexpr int monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leapYear = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return monthDays[month - 1] + (month == 2 && leapYear ? 1 : 0);
}

inline bool numericDateMark(char16_t c) { return c == u'-' || c == u'/'; }

inline std::u16string_view dateSuffix(char16_t mark, bool afterYear) {
    if (mark == u'年') return afterYear ? u"年" : u"月";
    return mark == u'/' ? u"/" : u"-";
}

inline std::u16string_view date(std::u16string_view text, char16_t mark) {
    const int year = component(text, 4, 4, 1, 9999);
    if (year < 0) return {};
    if (text.empty()) return dateSuffix(mark, true);
    if (!take(text, mark)) return {};
    const int month = component(text, mark == u'年' ? 1 : 2, 2, 1, 12);
    if (month < 0) return {};
    if (text.empty()) return dateSuffix(mark, false);
    if (mark != u'年' || !take(text, u'月')) return {};
    return component(text, 1, 2, 1, daysInMonth(year, month)) >= 0 && text.empty() ? u"日" : u"";
}

inline std::u16string_view time(std::u16string_view text, bool english) {
    if (component(text, english ? 2 : 1, 2, 0, 23) < 0) return {};
    if (text.empty()) return english ? u":" : u"时";
    if (english || !take(text, u'时') || component(text, 1, 2, 0, 59) < 0) return {};
    if (text.empty()) return u"分";
    if (!take(text, u'分')) return {};
    return component(text, 1, 2, 0, 59) >= 0 && text.empty() ? u"秒" : u"";
}

// Fill a single missing separator. The rest of the line must finish the
// labelled field, without consuming or replacing any surrounding text.
inline std::u16string_view dateGap(std::u16string_view left, std::u16string_view right, char16_t mark) {
    const int year = component(left, 4, 4, 1, 9999);
    if (year < 0) return {};
    const bool afterYear = left.empty(), chinese = mark == u'年';
    if (!afterYear && !take(left, mark)) return {};
    const int month = component(afterYear ? right : left, chinese ? 1 : 2, 2, 1, 12);
    if (month < 0 || !left.empty()) return {};
    if (afterYear && !take(right, chinese ? u'月' : mark)) return {};
    if (component(right, chinese ? 1 : 2, 2, 1, daysInMonth(year, month)) < 0) return {};
    if ((chinese && !take(right, u'日')) || !right.empty()) return {};
    return dateSuffix(mark, afterYear);
}

inline std::u16string_view timeGap(std::u16string_view left, std::u16string_view right, bool english) {
    if (component(left, english ? 2 : 1, 2, 0, 23) < 0) return {};
    const bool afterHour = left.empty();
    // An explicit colon fixes the style on either side of the gap. A bare
    // pair of minute digits on the right also calls for a colon.
    const bool bareMinutes = right.size() == 2 && right[1] >= u'0' && right[1] <= u'9';
    const char16_t mark = !afterHour ? left.front() : (right.size() > 2 ? right[2] : 0);
    const bool clock = (afterHour && bareMinutes) || mark == u':' || mark == u'：';
    if (english && !clock) return {};
    const auto colon = mark == u'：' ? u"：" : u":";
    if (!afterHour && !take(left, clock ? mark : u'时')) return {};
    if (component(afterHour ? right : left, clock ? 2 : 1, 2, 0, 59) < 0 || !left.empty()) return {};
    if (afterHour) {
        if (clock && right.empty()) return colon;
        if (!take(right, clock ? mark : u'分')) return {};
        if (!clock && right.empty()) return u"时";
    }
    if (component(right, clock ? 2 : 1, 2, 0, 59) < 0) return {};
    if ((!clock && !take(right, u'秒')) || !right.empty()) return {};
    return clock ? colon : (afterHour ? u"时" : u"分");
}

inline bool percent(std::u16string_view text) {
    const bool leadingZero = text.size() > 1 && text[0] == u'0' && text[1] != u'.';
    if (leadingZero) return false;
    const int whole = component(text, 1, 3, 0, 100);
    if (whole < 0) return false;
    if (text.empty()) return true;
    return take(text, u'.') && component(text, 1, 4, 0, whole == 100 ? 0 : 9999) >= 0 && text.empty();
}

inline std::u16string_view suggest(std::u16string_view before, std::u16string_view after) {
    if (before.size() > 32768 || after.size() > 32768) return {};
    const bool gap = !after.empty() && after.front() >= u'0' && after.front() <= u'9';
    if (!gap && !after.empty() && !local_prediction::separator(after.front())) return {};
    if (!gap) {
        // Whitespace or a comma may hide an existing separator, a percent
        // sign or a continuation of the same numeric value.
        const auto at = after.find_first_not_of(u" \t,，");
        if (at != std::u16string_view::npos &&
            std::u16string_view(u"0123456789-/:：%％").find(after[at]) != std::u16string_view::npos)
            return {};
    }
    if (gap) {
        // Validate this entire labelled field. A single terminating mark and
        // horizontal padding are outside it; never hide notes or extra digits
        // by trimming a prefix of a longer line.
        constexpr size_t maxRight = 16;
        const auto end = after.substr(0, maxRight + 1).find_first_of(u"\r\n");
        if (end != std::u16string_view::npos) after = after.substr(0, end);
        if (after.size() > maxRight) return {};
        while (after.back() == u' ' || after.back() == u'\t') after.remove_suffix(1);
        if (std::u16string_view(u".!?。！？").find(after.back()) != std::u16string_view::npos)
            after.remove_suffix(1);
        // The initial digit is still present. The longest remainder is mm分ss秒.
        if (after.size() > 6) return {};
    }
    const auto newline = before.find_last_of(u"\r\n");
    auto line = before.substr(newline == std::u16string_view::npos ? 0 : newline + 1);
    if (line.size() > 64) return {};
    line = trimLeadingSpace(line);
    const auto separator = line.find_first_of(u":：");
    if (separator == std::u16string_view::npos) return {};
    const auto label = line.substr(0, separator);
    const auto value = trimLeadingSpace(line.substr(separator + 1));
    std::u16string_view suffix;
    const bool iso = local_prediction::equalFold(label, u"ISO date");
    if (iso || label == u"日期" || local_prediction::equalFold(label, u"date")) {
        // Only year-first dates; the ISO label accepts hyphens exclusively.
        char16_t mark = label == u"日期" ? u'年' : u'-';
        if (!iso && value.size() > 4 && numericDateMark(value[4])) mark = value[4];
        if (!iso && gap && value.size() == 4 && after.size() > 2 && numericDateMark(after[2]))
            mark = after[2];
        suffix = gap ? dateGap(value, after, mark) : date(value, mark);
    } else if (label == u"时间" || local_prediction::equalFold(label, u"time"))
        suffix = gap ? timeGap(value, after, label != u"时间") : time(value, label != u"时间");
    else if (!gap && (label == u"百分比" || local_prediction::equalFold(label, u"percentage")) &&
             percent(value)) suffix = u"%";
    return local_prediction::duplicate(suffix, after) ? std::u16string_view{} : suffix;
}

}
