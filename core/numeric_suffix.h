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

inline std::u16string_view date(std::u16string_view text, bool iso) {
    const int year = component(text, 4, 4, 1, 9999);
    if (year < 0) return {};
    if (text.empty()) return iso ? u"-" : u"年";
    if (!take(text, iso ? u'-' : u'年')) return {};
    const int month = component(text, iso ? 2 : 1, 2, 1, 12);
    if (month < 0) return {};
    if (text.empty()) return iso ? u"-" : u"月";
    if (iso || !take(text, u'月')) return {};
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
inline std::u16string_view dateGap(std::u16string_view left, std::u16string_view right, bool iso) {
    const int year = component(left, 4, 4, 1, 9999);
    if (year < 0) return {};
    const bool afterYear = left.empty();
    if (!afterYear && !take(left, iso ? u'-' : u'年')) return {};
    const int month = component(afterYear ? right : left, iso ? 2 : 1, 2, 1, 12);
    if (month < 0 || !left.empty()) return {};
    if (afterYear && !take(right, iso ? u'-' : u'月')) return {};
    if (component(right, iso ? 2 : 1, 2, 1, daysInMonth(year, month)) < 0) return {};
    if ((!iso && !take(right, u'日')) || !right.empty()) return {};
    return iso ? u"-" : (afterYear ? u"年" : u"月");
}

inline std::u16string_view timeGap(std::u16string_view left, std::u16string_view right, bool english) {
    const size_t width = english ? 2 : 1;
    if (component(left, width, 2, 0, 23) < 0) return {};
    const bool afterHour = left.empty();
    if (!afterHour && !take(left, english ? u':' : u'时')) return {};
    if (component(afterHour ? right : left, width, 2, 0, 59) < 0 || !left.empty()) return {};
    if (afterHour) {
        if (english && right.empty()) return u":";
        if (!take(right, english ? u':' : u'分')) return {};
        if (!english && right.empty()) return u"时";
    }
    if (component(right, width, 2, 0, 59) < 0) return {};
    if ((!english && !take(right, u'秒')) || !right.empty()) return {};
    return english ? u":" : (afterHour ? u"时" : u"分");
}

inline std::u16string_view suggest(std::u16string_view before, std::u16string_view after) {
    if (before.size() > 32768 || after.size() > 32768) return {};
    const bool gap = !after.empty() && after.front() >= u'0' && after.front() <= u'9';
    if (!gap && !after.empty() && !local_prediction::separator(after.front())) return {};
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
    if (label == u"日期" || local_prediction::equalFold(label, u"ISO date"))
        suffix = gap ? dateGap(value, after, label != u"日期") : date(value, label != u"日期");
    else if (label == u"时间" || local_prediction::equalFold(label, u"time"))
        suffix = gap ? timeGap(value, after, label != u"时间") : time(value, label != u"时间");
    return local_prediction::duplicate(suffix, after) ? std::u16string_view{} : suffix;
}

}
