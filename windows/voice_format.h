#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <regex>
#include <string_view>

namespace wangshu::voice_format {

enum class Mode : unsigned { Raw, Math, Numbers };

inline int digit(wchar_t value) {
    if (value>=L'0'&&value<=L'9') return value-L'0';
    if (value==L'〇') return 0;
    if (value==L'两') return 2;
    const auto index=std::wstring_view(L"零一二三四五六七八九").find(value);
    return index==std::wstring_view::npos?-1:static_cast<int>(index);
}

inline std::wstring digits(std::wstring_view text) {
    std::wstring result;
    result.reserve(text.size());
    for (auto value:text) result.push_back(static_cast<wchar_t>(L'0'+digit(value)));
    return result;
}

inline bool asciiDigits(std::wstring_view text) {
    return text.find_first_not_of(L"0123456789")==std::wstring_view::npos;
}

inline int section(std::wstring_view text,bool afterLargeUnit) {
    if (afterLargeUnit&&text.size()>1&&digit(text.front())==0) text.remove_prefix(1);
    if (text.empty()) return -1;
    int result=0,pending=-1,previousUnit=10000;
    bool gap=false;
    for (size_t index=0;index<text.size();++index) {
        const auto character=text[index];
        const int number=digit(character);
        if (number>=0) {
            if (pending>=0) {
                if (text.size()>4||!asciiDigits(text)) return -1;
                int arabic=0;
                for (auto value:text) arabic=arabic*10+digit(value);
                return arabic;
            }
            if (number==0&&result!=0) {
                if (gap||index+1==text.size()) return -1;
                gap=true;
            } else pending=number;
            continue;
        }
        const int unit=character==L'千'?1000:character==L'百'?100:character==L'十'?10:0;
        if (!unit||unit>=previousUnit) return -1;
        if (index==0&&unit==10) pending=1;
        if (pending<=0||(result!=0&&((unit*10!=previousUnit)!=gap))) return -1;
        result+=pending*unit;
        previousUnit=unit;
        pending=-1;
        gap=false;
    }
    if (pending<0) return result;
    if (result!=0&&((previousUnit>10)!=gap)) return -1;
    return result+pending;
}

inline std::int64_t integer(std::wstring_view text) {
    if (text.empty()) return -1;
    std::int64_t total=0,previousUnit=(std::numeric_limits<std::int64_t>::max)();
    size_t start=0;
    for (size_t index=0;index<text.size();++index) {
        const auto unit=text[index]==L'亿'?100000000:text[index]==L'万'?10000:0;
        if (!unit) continue;
        if (unit>=previousUnit) return -1;
        const auto group=section(text.substr(start,index-start),start!=0);
        if (group<=0) return -1;
        total+=static_cast<std::int64_t>(group)*unit;
        previousUnit=unit;
        start=index+1;
    }
    if (start==text.size()) return total;
    const auto tail=section(text.substr(start),start!=0);
    if (start&&(tail<=0||(tail<previousUnit/10&&digit(text[start])!=0))) return -1;
    return tail<0?-1:total+tail;
}

template<class Convert>
inline std::wstring rewrite(const std::wstring& text,const std::wregex& pattern,Convert convert) {
    std::wstring result;
    size_t copied=0;
    for (std::wsregex_iterator it(text.begin(),text.end(),pattern),end;it!=end;++it) {
        const auto start=static_cast<size_t>(it->position());
        result.append(text,copied,start-copied);
        result+=convert(*it,start?text[start-1]:L'\0');
        copied=start+it->length();
    }
    result.append(text,copied,std::wstring::npos);
    return result;
}

inline bool numberCharacter(wchar_t value) {
    return digit(value)>=0||std::wstring_view(L"十百千万亿点负").find(value)!=std::wstring_view::npos;
}

inline bool embeddedQuantity(std::wstring_view text, size_t start, bool spokenMinus) {
    if (!start) return false;
    const auto previous = text[start - 1];
    if (spokenMinus && (previous == L'+' || previous == L'-')) return true;
    if (start < 2 || std::wstring_view(L"@_/\\#=+-?&%").find(previous) == std::wstring_view::npos)
        return false;
    const auto prefix = text[start - 2];
    return (prefix >= L'A' && prefix <= L'Z') || (prefix >= L'a' && prefix <= L'z') ||
           (prefix >= L'0' && prefix <= L'9') || prefix == L'_';
}

inline bool structuredNumberStart(wchar_t previous) {
    return previous&&(numberCharacter(previous)||(previous>=L'A'&&previous<=L'Z')||
        (previous>=L'a'&&previous<=L'z')||std::wstring_view(L".@_/\\#=+-?&%").find(previous)!=std::wstring_view::npos);
}

inline bool identifierChar(wchar_t c) {
    return (c>=L'A'&&c<=L'Z') || (c>=L'a'&&c<=L'z') || (c>=L'0'&&c<=L'9') || c==L'_'
        || (c>=L'Ａ'&&c<=L'Ｚ') || (c>=L'ａ'&&c<=L'ｚ') || (c>=L'０'&&c<=L'９') || c==L'＿';
}

// Preserve attached code and path components without consuming sentence punctuation.
inline bool embeddedDateOrPercent(std::wstring_view text,const std::wsmatch& match,wchar_t previous) {
    if (structuredNumberStart(previous)||identifierChar(previous)||
        std::wstring_view(L"＝＋－＃＠／＼＆").find(previous)!=std::wstring_view::npos) return true;
    const auto end=static_cast<size_t>(match.position()+match.length());
    if (end==text.size()) return false;
    const auto next=text[end];
    if (identifierChar(next)) {
        size_t i=end;
        while (i<text.size()&&i-end<2&&((text[i]>=L'0'&&text[i]<=L'9')||
               (text[i]>=L'０'&&text[i]<=L'９'))) ++i;
        return !(i>end&&i<text.size()&&std::wstring_view(L"点时:：").find(text[i])!=std::wstring_view::npos);
    }
    if (end+1==text.size()||!identifierChar(text[end+1])) return false;
    if (next==L'-') {
        // A complete upper day or percentage can follow a hyphen in prose.
        static const std::wstring rangeEnd=LR"((?=$|[ \t\r\n，。！？、；：,;!㐀-鿿]))";
        static const std::wregex dayRange(L"-(?:0?[1-9]|[12][0-9]|3[01])[日号]"+rangeEnd);
        static const std::wregex percentRange(L"-[0-9]{1,20}(?:[.][0-9]{1,12})?[%％]"+rangeEnd);
        const auto last=text[end-1];
        const auto& range=last==L'日'||last==L'号'?dayRange:percentRange;
        return !std::regex_search(text.begin()+end,text.end(),range,std::regex_constants::match_continuous);
    }
    if (next==L'?') {
        size_t i=end+1;
        while (i<text.size()&&identifierChar(text[i])) ++i;
        return i<text.size()&&text[i]==L'=';
    }
    return std::wstring_view(L".@/\\#=+-&＝＋－＃＠／＼＆").find(next)!=std::wstring_view::npos;
}

inline std::int64_t dateField(std::wstring_view value) {
    if (value.size()==2&&digit(value[0])==0&&digit(value[1])>=0) return digit(value[1]);
    return integer(value);
}

inline bool sportCue(wchar_t previous) {
    return !structuredNumberStart(previous) && std::wstring_view(L"对對占").find(previous)==std::wstring_view::npos;
}

inline std::int64_t sportNumber(std::wstring text) {
    std::replace(text.begin(),text.end(),L'兩',L'两');
    const bool hasArabic=text.find_first_of(L"0123456789")!=std::wstring::npos;
    if (hasArabic&&!asciiDigits(text)) return -1;
    if (text.size()>1&&digit(text.front())==0) return -1;
    const auto value=integer(text);
    return value<=999?value:-1;
}

// Same explicit contexts as Android VoiceNumberFormat. Uncertain forms and
// existing punctuation are preserved.
inline size_t classifierLink(std::wstring_view text, size_t at) {
    if (text.substr(at, 2) == L"接着") return 2;
    return at < text.size() && std::wstring_view(L"接比又").find(text[at]) != std::wstring_view::npos ? 1 : 0;
}

// Match the bounded topic and count cues from Android VoiceNumberFormat.
inline bool topicOne(std::wstring_view text, size_t left, size_t start) {
    static const std::wregex idiom(
        L"个(?:劲儿|劲地|不留神|不小心|不当心|顶俩)");
    static const std::wregex topic(
        L"(?:个[ \\t]{0,4}(?:问题|疑问|建议|意见|想法|主意|办法|道理|变化|习惯|看法|思路|念头|愿望|话题|感受|角度|故事|梦)|件[ \\t]{0,4}(?:事情|[大小好坏怪难喜幸趣乐憾急新真]?事))(?=$|[ \\t，。！？!?；;：:,.…“”‘’）呀啊吗呢吧哦么没得想要跟需来去看让能可会真就很挺])");
    static const std::wregex introducer(
        L"(?:有|问[你您我他她]?|提[出到]?|请教|想[到起出]?|发现|听说|[遇碰]到|产生|换|商量|讨论|说|讲|聊|分享|明白|悟出|做|告诉[你您我他她]?|当成|是|带来|抱着)了?$");
    static const std::wregex quota(
        L"(?:[每各只仅限共剩缺差均总]|[合累统]计|数量|最多|最少|至少|至多|(?:^|[^能])不能|不超|需要|允许|正好|刚好|恰好|[0-9一二三四五六七八九十两][人组次个件项])[\u4e00-\u9fff \\t]{0,10}$");
    static const std::wregex count_follows(
        L"[ \\t]{0,2}(?:就(?:够|行|可以)|即可|[以之][内上下]|为限|还是|或者|[和及与或、]?[0-9一二三四五六七八九十两][个件])");
    const auto at = text.begin() + start + 1;
    constexpr auto here = std::regex_constants::match_continuous;
    if (std::regex_search(at, text.end(), idiom, here)) return true;
    std::match_results<std::wstring_view::const_iterator> noun;
    if (!std::regex_search(at, text.end(), noun, topic, here)) return false;
    const auto from = text.begin() + (left > 12 ? left - 12 : 0);
    return std::regex_search(from, text.begin() + left, introducer)
            && !std::regex_search(from, text.begin() + left, quota)
            && !std::regex_search(noun[0].second, text.end(), count_follows, here);
}

// Keep lexical 一 in classifier phrases. A direction alone can also be
// the end of a verb or location (剩下, 桌上), followed by a real count.
inline bool lexicalOne(std::wstring_view text, size_t start) {
    const wchar_t unit = text[start + 1];
    if (unit != L'个' && unit != L'件') return false;
    const auto has = [](std::wstring_view set, wchar_t c) { return set.find(c) != set.npos; };
    size_t left = start;
    while (left && (text[left - 1] == L' ' || text[left - 1] == L'\t')) --left;
    const wchar_t previous = left ? text[left - 1] : L'\0';
    const size_t end = start + 2;
    // Before a pause, 红色的一个 is a count. A following noun can form 的一个样品.
    if (previous == L'的' && end < text.size() && text[end] >= L'\u4e00' && text[end] <= L'\u9fff')
        return true;
    if (has(L"每任同另这那哪某第逐又", previous) || (left >= 2 && text.substr(left - 2, 2) == L"没有"))
        return true;
    if (has(L"上下前后", previous)) {
        if (left == 1) return true;
        const wchar_t cue = text[left - 2];
        if (has(L" \t\r\n，。！？：、；,;:!?“‘（(", cue)) return true;
        if (text.substr(left - 2, 2) == L"最后" || text.substr(left - 2, 2) == L"最前") return true;
        if (has(L"把与和同跟比从到是的或及", cue)
                || has(L"看读听说查选等播讲谈念翻跳转轮挑问论", cue)) return true;
    }

    if (end < text.size() && text[end] == unit) {
        // The second classifier can start a noun (个人, 件号, 件数).
        if (end + 1 >= text.size()) return true;
        const wchar_t tail = text[end + 1];
        if (unit == L'个') return !has(L"人性体案别税例股", tail);
        if (tail == L'数') {
            // A result or aspect after 数 makes it a verb (一件件数清).
            return end + 2 >= text.size() || has(L"清完好过着到出一，。！？、,.!?", text[end + 2]);
        }
        return !has(L"号重价码名型", tail);
    }
    const size_t next = end + classifierLink(text, end);
    if (next + 1 < text.size() && text[next] == L'一' && text[next + 1] == unit) return true;
    size_t prior = start;
    if (prior >= 2 && text.substr(prior - 2, 2) == L"接着") prior -= 2;
    else if (prior && classifierLink(text, prior - 1) == 1) --prior;
    if (prior >= 2 && text[prior - 2] == L'一' && text[prior - 1] == unit
            && (prior == 2 || (!numberCharacter(text[prior - 3]) && text[prior - 3] != L'两'))) return true;

    if (text.substr(end, 2) == L"不落" || (end + 1 < text.size()
            && has(L"也都", text[end]) && has(L"别不没未无", text[end + 1]))) return true;
    if (text.substr(end, 1) == L"在" && (!left || has(L"，,。！？!?；;：:、", previous))) return true;
    // Skip horizontal space within one spoken clause.
    size_t word = end;
    while (word < text.size() && (text[word] == L' ' || text[word] == L'\t')) ++word;
    if (previous == L'是' && word < text.size()) {
        const wchar_t head = text[word];
        const bool subject = left >= 2 && has(L"这那我你他她它谁就只也真才便", text[left - 2]);
        size_t limit = word;
        while (limit < text.size() && limit - word < 10) {
            const wchar_t c = text[limit];
            if (c < L'\u4e00' || c > L'\u9fff' || digit(c) >= 0) break;
            ++limit;
        }
        size_t modifier = word;
        while (modifier < limit && text[modifier] != L'的') ++modifier;
        const bool description = modifier >= word + 2 && modifier + 1 < limit;
        const auto hint = text.substr(word, 2);
        if (head >= L'\u4e00' && head <= L'\u9fff' && digit(head) < 0
                && (subject || description) && hint != L"小时" && !has(L"月年季度周", head)
                && hint != L"还是" && hint != L"或者" && hint != L"人次" && hint != L"人份")
            return true;
    }
    if (unit == L'个' && word < text.size() && text[word] == L'人'
            && text.substr(word, 2) != L"人次" && text.substr(word, 2) != L"人份"
            && text.substr(word, 2) != L"人头") {
        const auto cue = left >= 2 ? text.substr(left - 2, 2) : std::wstring_view{};
        if (has(L"我你他她它谁", previous) || cue == L"自己" || cue == L"习惯"
                || cue == L"喜欢" || cue == L"宁愿" || cue == L"打算"
                || (previous == L'想' && left >= 2 && has(L"我你他她谁", text[left - 2]))
                || text.substr(word + 1, 3) == L"的时候") return true;
    }
    if (previous == L'是' || previous == L'有') {
        const auto hint = text.substr(end, 2);
        if (text.substr(end, 1) == L"很" || hint == L"非常" || text.substr(end, 1) == L"挺"
                || hint == L"比较" || hint == L"值得") return true;
    }
    return topicOne(text, left, start);
}

inline std::wstring numbers(const std::wstring& text) {
    if (text.size()>8192) return text;
    static const std::wstring digitClass=L"0-9零〇一二三四五六七八九";
    static const std::wstring integerClass=digitClass+L"两十百千万亿";
    static const std::wstring numberClass=integerClass+L"点负";
    static const std::wstring units=L"摄氏度|度|公斤|千克|克|公里|英里|厘米|毫米|米|毫升|升|小时|个|件|元";
    static const std::wstring percentPrefix=L"百分之";
    static const std::wregex date(L"(["+digitClass+L"]{4})年(["+integerClass+L"]{1,3})月(["+integerClass+L"]{1,3})([日号])");
    // Java's default regex whitespace is ASCII. The wide CRT class can
    // also include ideographic spaces, so state the accepted set explicitly.
    static const std::wstring space=LR"([ \t\n\x0B\f\r]*)";
    static const std::wregex identifier(L"((?:验证码|邮编|编号|序列号)(?:是|为|[：:])"+space+
        L")(["+digitClass+L"]{1,20})(?="+space+L"(?:[。！？!?，,；;]|$))");
    static const std::wregex quantity(L"(负?["+integerClass+L"]{1,20}?)(?:点(["+digitClass+L"]{1,12}))?(?="+units+L")");
    static const std::wregex percent(L"(负?)"+percentPrefix+L"(负?)(["+integerClass+
        L"]{1,20})(?:[点.](["+digitClass+L"]{1,12}))?(?!["+numberClass+L".%％]|"+units+
        L"|[到至](?!负?"+percentPrefix+L")["+numberClass+L"])");
    auto dates=rewrite(text,date,[&text](const std::wsmatch& match,wchar_t previous) {
        if (embeddedDateOrPercent(text,match,previous)) return match.str();
        const int year=std::stoi(digits(match[1].str()));
        const auto month=dateField(match[2].str()),day=dateField(match[3].str());
        constexpr int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
        if (!year||month<1||month>12||day<1) return match.str();
        const bool leap=year%4==0&&(year%100!=0||year%400==0);
        if (day>days[month-1]+(month==2&&leap?1:0)) return match.str();
        return std::to_wstring(year)+L"年"+std::to_wstring(month)+L"月"+std::to_wstring(day)+match[4].str();
    });
    static const std::wregex calendarYear(
        LR"(((?:生于|建于|成立于|始于|截至|直到)|(?:^|[。！？!?；;])[ \t]*)((?:一[〇零一二三四五六七八九]{3}|二[〇零][〇零一二三四五六七八九]{2}))年)");
    static const std::wregex yearEvent(
        LR"((?:(?![〇零一二三四五六七八九十百千万亿两年月日号级級龄齡代至到])[㐀-鿿]){2,6}[前后时])");
    auto years=rewrite(dates,calendarYear,[&dates](const std::wsmatch& match,wchar_t) {
        const auto end=static_cast<size_t>(match.position()+match.length());
        const auto cue=match[1].str();
        const bool anchored=!cue.empty() && (cue.back()==L'于' || cue==L"截至" || cue==L"直到");
        const bool comma=end<dates.size() && std::wstring_view(L"，,").find(dates[end])!=std::wstring_view::npos;
        const bool ended=end==dates.size() || std::wstring_view(L"。！？!?；;").find(dates[end])!=std::wstring_view::npos;
        if (comma || (anchored && (ended || std::regex_search(dates.cbegin()+end,dates.cend(),yearEvent,
                std::regex_constants::match_continuous)))) {
            return cue+digits(match[2].str())+L"年";
        }
        return match.str();
    });
    auto ids=rewrite(years,identifier,[](const std::wsmatch& match,wchar_t) {
        return match[1].str()+digits(match[2].str());
    });
    auto percentages=rewrite(ids,percent,[&ids](const std::wsmatch& match,wchar_t previous) {
        if (embeddedDateOrPercent(ids,match,previous)) return match.str();
        const bool leadingMinus=match[1].length()!=0,internalMinus=match[2].length()!=0;
        if (leadingMinus&&internalMinus) return match.str();
        const auto whole=match[3].str();
        const auto value=whole==L"百"?100:integer(whole);
        if (value<0) return match.str();
        return (leadingMinus||internalMinus?L"-":L"")+std::to_wstring(value)+
            (match[4].matched?L"."+digits(match[4].str()):L"")+L"%";
    });
    auto quantities=rewrite(percentages,quantity,[&percentages](const std::wsmatch& match,wchar_t previous) {
        if (numberCharacter(previous)||previous==L'.'||(previous>=L'A'&&previous<=L'Z')||
            (previous>=L'a'&&previous<=L'z')) return match.str();
        const auto start=static_cast<size_t>(match.position());
        // Leave the numeral of a rejected percentage intact.
        if (start>=percentPrefix.size()&&percentages.compare(start-percentPrefix.size(),percentPrefix.size(),percentPrefix)==0)
            return match.str();
        const auto whole=match[1].str();
        if (!match[2].matched&&asciiDigits(whole)) return match.str();
        const bool negative=whole.front()==L'负';
        if (embeddedQuantity(percentages,start,negative)) return match.str();
        if (!match[2].matched && whole == L"一" && lexicalOne(percentages, start)) return match.str();
        const auto value=integer(std::wstring_view(whole).substr(negative?1:0));
        if (value<0||(!value&&!match[2].matched&&!negative)) return match.str();
        return (negative?L"-":L"")+std::to_wstring(value)+
               (match[2].matched?L"."+digits(match[2].str()):L"");
    });
    static const std::wstring sportNumberPattern=L"["+digitClass+L"两兩十百]{1,5}";
    static const std::wstring sportBoundary=L"[。！？!?，,；;：:、）)]|\\.(?=[ \\t]|$)|$";
    static const std::wregex score(
        L"(比分[ \\t]*(?:将会是|將會是|将是|將是|会是|會是|是|为|為|[：:])?[ \\t]*)"
        L"("+sportNumberPattern+L")([ \\t]*比[ \\t]*)("+sportNumberPattern+L")"
        L"(?=[ \\t]*(?:"+sportBoundary+L"|[结結]束|告[终終]|[领領]先|落[后後]|"
        L"[获獲][胜勝]|取[胜勝]|[险險][胜勝]|[战戰][胜勝平]|打平|[击擊][败敗]|不[敌敵]|淘汰))");
    static const std::wregex streak(
        L"((?:连[胜败输]|連[勝敗輸])[ \\t]*)("+sportNumberPattern+L")([ \\t]*[场場局])"
        L"(?=[ \\t]*(?:"+sportBoundary+L"|比[赛賽]|[后後]|以[来來]|"
        L"的(?:局面|[记記纪紀][录錄]|[战戰][绩績]|球[队隊])))");
    // Match the lower endpoint only when the upper endpoint has a normalized unit.
    static const std::wregex measureRange(L"(步行|走了|行驶|距离为|距离是|气温在|温度在)(负?)(["+
        integerClass+L"]{1,20})(?:点(["+digitClass+L"]{1,12}))?(?=[到至]-?[0-9]+(?:[.][0-9]+)?(?:"+units+L"))");
    auto ranges=rewrite(quantities,measureRange,[](const std::wsmatch& match,wchar_t previous) {
        const auto lower=integer(match[3].str());
        if (lower<0||structuredNumberStart(previous)) return match.str();
        return match[1].str()+(match[2].length()?L"-":L"")+std::to_wstring(lower)+
               (match[4].matched?L"."+digits(match[4].str()):L"");
    });
    auto scores=rewrite(ranges,score,[](const std::wsmatch& match,wchar_t previous) {
        if (!sportCue(previous)) return match.str();
        const auto first=sportNumber(match[2].str()),second=sportNumber(match[4].str());
        return first<0||second<0?match.str():match[1].str()+std::to_wstring(first)+match[3].str()+std::to_wstring(second);
    });
    return rewrite(scores,streak,[](const std::wsmatch& match,wchar_t previous) {
        if (!sportCue(previous)) return match.str();
        const auto count=sportNumber(match[2].str());
        return count<=0?match.str():match[1].str()+std::to_wstring(count)+match[3].str();
    });
}

}
